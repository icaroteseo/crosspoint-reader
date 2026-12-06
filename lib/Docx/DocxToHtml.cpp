#include "DocxToHtml.h"

#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

constexpr size_t OUT_BUF_SIZE = 4096;
// Bounds for the lookup tables: about 40 KB of heap in total at the caps, which must fit beside
// the inflate window on boards without PSRAM. Content past a cap loses its image or formatting.
constexpr size_t MAX_IMAGES = 256;
constexpr size_t MAX_STYLES = 160;
constexpr size_t MAX_LIST_ENTRIES = 512;
constexpr size_t MAX_METADATA_LENGTH = 200;
constexpr int MAX_STYLE_INHERITANCE_PASSES = 8;

bool is(const char* name, const char* expected) { return strcmp(name, expected) == 0; }

const char* attribute(const XML_Char** atts, const char* name) {
  for (int i = 0; atts[i]; i += 2) {
    if (strcmp(atts[i], name) == 0) return atts[i + 1];
  }
  return nullptr;
}

// OOXML on/off properties are on when present, unless w:val turns them off.
bool isOn(const XML_Char** atts) {
  const char* val = attribute(atts, "w:val");
  return !val || !(is(val, "0") || is(val, "false") || is(val, "off") || is(val, "none"));
}

int intAttribute(const XML_Char** atts, const char* name, int fallback = -1) {
  const char* val = attribute(atts, name);
  if (!val || *val < '0' || *val > '9') return fallback;
  return static_cast<int>(std::min<long>(strtol(val, nullptr, 10), UINT16_MAX));
}

bool endsWith(std::string_view text, std::string_view suffix) {
  return text.size() >= suffix.size() && text.substr(text.size() - suffix.size()) == suffix;
}

bool equalsIgnoreCase(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); i++) {
    const char ca = a[i] >= 'A' && a[i] <= 'Z' ? static_cast<char>(a[i] + 32) : a[i];
    if (ca != b[i]) return false;
  }
  return true;
}

// Word names its built-in heading styles "heading 1".."heading 9" in every language.
uint8_t headingLevelFromStyleName(std::string_view name) {
  if (equalsIgnoreCase(name, "title")) return 1;
  if (name.size() == 9 && equalsIgnoreCase(name.substr(0, 8), "heading ") && name[8] >= '1' && name[8] <= '9') {
    return static_cast<uint8_t>(std::min(name[8] - '0', 6));
  }
  return 0;
}

char alignmentFromJc(const char* val) {
  if (val && is(val, "center")) return 'c';
  if (val && (is(val, "right") || is(val, "end"))) return 'r';
  return 0;
}

bool isDisplayableImage(std::string_view target) {
  for (const char* ext : {".png", ".jpg", ".jpeg", ".gif", ".bmp"}) {
    const std::string_view e(ext);
    if (target.size() > e.size() && equalsIgnoreCase(target.substr(target.size() - e.size()), e)) return true;
  }
  return false;
}

}  // namespace

const DocxParts::Image* DocxParts::findImage(std::string_view id) const {
  for (const auto& image : images) {
    if (image.id == id) return &image;
  }
  return nullptr;
}

const DocxParts::Style* DocxParts::findStyle(std::string_view id) const {
  for (const auto& style : styles) {
    if (style.id == id) return &style;
  }
  return nullptr;
}

bool DocxParts::isBulletList(uint16_t numId, uint8_t level) const {
  for (const auto& list : lists) {
    if (list.numId != numId) continue;
    for (const auto& bullet : bulletLevels) {
      if (bullet.abstractId == list.abstractId && bullet.level == level) return true;
    }
    return false;
  }
  return true;
}

void DocxParts::resolveStyleInheritance() {
  for (int pass = 0; pass < MAX_STYLE_INHERITANCE_PASSES; pass++) {
    bool changed = false;
    for (auto& style : styles) {
      if (style.basedOn.empty()) continue;
      const Style* base = findStyle(style.basedOn);
      if (!base) continue;
      const Style before = style;
      if (style.headingLevel == 0) style.headingLevel = base->headingLevel;
      if (style.numId == 0) {
        style.numId = base->numId;
        style.listLevel = base->listLevel;
      }
      style.bold = style.bold || base->bold;
      style.italic = style.italic || base->italic;
      if (style.align == 0) style.align = base->align;
      changed = changed || style.headingLevel != before.headingLevel || style.numId != before.numId ||
                style.bold != before.bold || style.italic != before.italic || style.align != before.align;
    }
    if (!changed) break;
  }
  for (auto& style : styles) {
    style.basedOn.clear();
    style.basedOn.shrink_to_fit();
  }
}

DocxToHtml::DocxToHtml(Part part, DocxParts& parts, Print* html, std::string_view title)
    : part(part), parts(parts), html(html) {
  parser = XML_ParserCreate(nullptr);
  if (!parser) {
    LOG_ERR("DOCX", "OOM: XML parser");
    ok = false;
    return;
  }
  XML_SetUserData(parser, this);
  XML_SetElementHandler(parser, onStart, onEnd);
  XML_SetCharacterDataHandler(parser, onText);

  if (part != Part::Document) return;
  outBuf = makeUniqueNoThrow<uint8_t[]>(OUT_BUF_SIZE);
  if (!outBuf || !html) {
    LOG_ERR("DOCX", "OOM: %u byte output buffer", static_cast<unsigned>(OUT_BUF_SIZE));
    ok = false;
    return;
  }
  put("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n");
  put(CACHE_VERSION_TAG);
  put("\n<!DOCTYPE html>\n<html>\n<head><title>");
  putEscaped(title);
  put("</title></head>\n<body>\n");
}

DocxToHtml::~DocxToHtml() {
  if (parser) XML_ParserFree(parser);
}

size_t DocxToHtml::write(uint8_t b) { return write(&b, 1); }

size_t DocxToHtml::write(const uint8_t* data, size_t size) {
  if (!ok) return 0;
  if (XML_Parse(parser, reinterpret_cast<const char*>(data), static_cast<int>(size), 0) == XML_STATUS_ERROR) {
    LOG_ERR("DOCX", "XML error at line %lu: %s", static_cast<unsigned long>(XML_GetCurrentLineNumber(parser)),
            XML_ErrorString(XML_GetErrorCode(parser)));
    ok = false;
    return 0;
  }
  return ok ? size : 0;
}

bool DocxToHtml::finish() {
  if (ok && XML_Parse(parser, nullptr, 0, 1) == XML_STATUS_ERROR) {
    LOG_ERR("DOCX", "XML error at end of part: %s", XML_ErrorString(XML_GetErrorCode(parser)));
    ok = false;
  }
  if (part == Part::Document && outBuf && html) {
    closeLists();
    put("\n</body>\n</html>\n");
    flush();
  }
  return ok;
}

void DocxToHtml::flush() {
  if (outPos > 0) {
    if (html->write(outBuf.get(), outPos) != outPos) {
      LOG_ERR("DOCX", "Failed to write converted HTML (write error or disk full)");
      ok = false;
    }
    outPos = 0;
  }
}

void DocxToHtml::put(std::string_view s) {
  for (const char c : s) {
    outBuf[outPos++] = static_cast<uint8_t>(c);
    if (outPos == OUT_BUF_SIZE) flush();
  }
}

void DocxToHtml::putEscaped(std::string_view s) {
  for (const char c : s) {
    switch (c) {
      case '&':
        put("&amp;");
        break;
      case '<':
        put("&lt;");
        break;
      case '>':
        put("&gt;");
        break;
      case '"':
        put("&quot;");
        break;
      default:
        put(std::string_view(&c, 1));
        break;
    }
  }
}

void XMLCALL DocxToHtml::onStart(void* userData, const XML_Char* name, const XML_Char** atts) {
  auto* self = static_cast<DocxToHtml*>(userData);
  if (self->skipDepth > 0) {
    self->skipDepth++;
    return;
  }
  switch (self->part) {
    case Part::Document:
      self->startDocument(name, atts);
      break;
    case Part::Relationships:
      self->startRelationships(name, atts);
      break;
    case Part::Styles:
      self->startStyles(name, atts);
      break;
    case Part::Numbering:
      self->startNumbering(name, atts);
      break;
    case Part::CoreProperties:
      if (is(name, "dc:title")) self->coreField = &self->parts.title;
      if (is(name, "dc:creator")) self->coreField = &self->parts.author;
      break;
  }
}

void XMLCALL DocxToHtml::onEnd(void* userData, const XML_Char* name) {
  auto* self = static_cast<DocxToHtml*>(userData);
  if (self->skipDepth > 0) {
    self->skipDepth--;
    return;
  }
  switch (self->part) {
    case Part::Document:
      self->endDocument(name);
      break;
    case Part::Styles:
      if (is(name, "w:style") && self->inStyle) {
        self->inStyle = false;
        // A style that sets nothing used here and has no base cannot affect the output.
        const DocxParts::Style& st = self->style;
        const bool useful =
            st.headingLevel > 0 || st.numId > 0 || st.bold || st.italic || st.align != 0 || !st.basedOn.empty();
        if (useful && self->parts.styles.size() < MAX_STYLES && !st.id.empty()) {
          self->parts.styles.push_back(std::move(self->style));
        }
      }
      break;
    case Part::Numbering:
      if (is(name, "w:abstractNum")) self->abstractId = -1;
      if (is(name, "w:num")) self->numId = -1;
      break;
    case Part::CoreProperties:
      self->coreField = nullptr;
      break;
    case Part::Relationships:
      break;
  }
}

void XMLCALL DocxToHtml::onText(void* userData, const XML_Char* text, int len) {
  auto* self = static_cast<DocxToHtml*>(userData);
  if (self->skipDepth > 0 || len <= 0) return;
  const std::string_view chars(text, static_cast<size_t>(len));
  if (self->part == Part::Document) {
    if (self->inText) self->writeText(chars);
  } else if (self->coreField && self->coreField->size() + chars.size() <= MAX_METADATA_LENGTH) {
    self->coreField->append(chars);
  }
}

void DocxToHtml::startRelationships(const char* name, const XML_Char** atts) {
  if (!is(name, "Relationship") || parts.images.size() >= MAX_IMAGES) return;
  const char* id = attribute(atts, "Id");
  const char* type = attribute(atts, "Type");
  const char* target = attribute(atts, "Target");
  const char* mode = attribute(atts, "TargetMode");
  if (!id || !type || !target || !endsWith(type, "/image") || (mode && is(mode, "External"))) return;

  // Targets are relative to word/, where the document part lives. Absolute ones start at the archive root.
  std::string_view path(target);
  std::string relative;
  if (path.substr(0, 6) == "/word/") {
    relative = path.substr(6);
  } else if (!path.empty() && path.front() == '/') {
    relative = "../";
    relative += path.substr(1);
  } else {
    relative = path;
  }
  parts.images.push_back({id, std::move(relative)});
}

void DocxToHtml::startStyles(const char* name, const XML_Char** atts) {
  if (is(name, "w:style")) {
    style = DocxParts::Style();
    const char* id = attribute(atts, "w:styleId");
    if (id) style.id = id;
    inStyle = true;
    return;
  }
  if (!inStyle) return;
  // Table styles format single rows or columns here; that is not the style's own formatting.
  if (is(name, "w:tblStylePr")) {
    skipDepth = 1;
    return;
  }
  const char* val = attribute(atts, "w:val");
  if (is(name, "w:name") && val) {
    style.headingLevel = std::max(style.headingLevel, headingLevelFromStyleName(val));
  } else if (is(name, "w:basedOn") && val) {
    style.basedOn = val;
  } else if (is(name, "w:outlineLvl")) {
    const int level = intAttribute(atts, "w:val");
    if (level >= 0 && level < 6 && style.headingLevel == 0) style.headingLevel = static_cast<uint8_t>(level + 1);
  } else if (is(name, "w:numId")) {
    style.numId = static_cast<uint16_t>(intAttribute(atts, "w:val", 0));
  } else if (is(name, "w:ilvl")) {
    style.listLevel = static_cast<uint8_t>(std::min(intAttribute(atts, "w:val", 0), MAX_LIST_DEPTH - 1));
  } else if (is(name, "w:b")) {
    style.bold = isOn(atts);
  } else if (is(name, "w:i")) {
    style.italic = isOn(atts);
  } else if (is(name, "w:jc")) {
    style.align = alignmentFromJc(val);
  }
}

void DocxToHtml::startNumbering(const char* name, const XML_Char** atts) {
  if (is(name, "w:abstractNum")) {
    abstractId = intAttribute(atts, "w:abstractNumId");
  } else if (is(name, "w:num")) {
    numId = intAttribute(atts, "w:numId");
  } else if (is(name, "w:lvl")) {
    listLevel = intAttribute(atts, "w:ilvl");
  } else if (is(name, "w:numFmt")) {
    const char* val = attribute(atts, "w:val");
    // Level overrides inside w:num are ignored; the abstract definition decides.
    if (val && is(val, "bullet") && abstractId >= 0 && numId < 0 && listLevel >= 0 && listLevel < MAX_LIST_DEPTH &&
        parts.bulletLevels.size() < MAX_LIST_ENTRIES) {
      parts.bulletLevels.push_back({static_cast<uint16_t>(abstractId), static_cast<uint8_t>(listLevel)});
    }
  } else if (is(name, "w:abstractNumId") && numId >= 0 && parts.lists.size() < MAX_LIST_ENTRIES) {
    const int target = intAttribute(atts, "w:val");
    if (target >= 0) parts.lists.push_back({static_cast<uint16_t>(numId), static_cast<uint16_t>(target)});
  }
}

void DocxToHtml::startDocument(const char* name, const XML_Char** atts) {
  // Not converted: text boxes, the legacy copy of a drawing, tracked deletions and moves, and the
  // "before" side of tracked formatting changes (w:pPrChange, w:rPrChange, ...).
  if (is(name, "w:txbxContent") || is(name, "mc:Fallback") || is(name, "w:del") || is(name, "w:moveFrom") ||
      (name[0] == 'w' && endsWith(name, "Change"))) {
    skipDepth = 1;
    return;
  }

  if (is(name, "w:t")) {
    inText = inRun && !run.hidden;
  } else if (is(name, "w:r")) {
    inRun = true;
    run = Run();
    // Headings are already bold in the reader.
    run.bold = paragraph.bold && paragraph.headingLevel == 0;
    run.italic = paragraph.italic;
  } else if (is(name, "w:rPr")) {
    inRunProps = inRun && !inParagraphProps;
  } else if (inRunProps) {
    if (is(name, "w:b")) {
      run.bold = isOn(atts);
    } else if (is(name, "w:i")) {
      run.italic = isOn(atts);
    } else if (is(name, "w:u")) {
      run.underline = isOn(atts);
    } else if (is(name, "w:strike") || is(name, "w:dstrike")) {
      run.strike = isOn(atts);
    } else if (is(name, "w:vanish")) {
      run.hidden = isOn(atts);
    } else if (is(name, "w:rStyle")) {
      const char* id = attribute(atts, "w:val");
      const DocxParts::Style* characterStyle = id ? parts.findStyle(id) : nullptr;
      if (characterStyle) {
        run.bold = run.bold || characterStyle->bold;
        run.italic = run.italic || characterStyle->italic;
      }
    }
  } else if (is(name, "w:p")) {
    inParagraph = true;
    paragraph = Paragraph();
  } else if (is(name, "w:pPr")) {
    inParagraphProps = inParagraph && !inRun;
  } else if (inParagraphProps) {
    if (is(name, "w:pStyle")) {
      applyParagraphStyle(attribute(atts, "w:val"));
    } else if (is(name, "w:numId")) {
      paragraph.numId = static_cast<uint16_t>(intAttribute(atts, "w:val", 0));
    } else if (is(name, "w:ilvl")) {
      paragraph.listLevel = static_cast<uint8_t>(std::min(intAttribute(atts, "w:val", 0), MAX_LIST_DEPTH - 1));
    } else if (is(name, "w:jc")) {
      paragraph.align = alignmentFromJc(attribute(atts, "w:val"));
    }
  } else if (is(name, "w:tab")) {
    if (inRun) writeText(" ");
  } else if (is(name, "w:br") || is(name, "w:cr")) {
    const char* type = attribute(atts, "w:type");
    if (inRun && !run.hidden && !(type && (is(type, "page") || is(type, "column")))) {
      openParagraph();
      put("<br />");
    }
  } else if (is(name, "w:noBreakHyphen")) {
    if (inRun) writeText("-");
  } else if (is(name, "a:blip")) {
    writeImage(attribute(atts, "r:embed"));
  } else if (is(name, "v:imagedata")) {
    writeImage(attribute(atts, "r:id"));
  } else if (is(name, "w:tbl")) {
    // A nested table is flattened into the cell that holds it.
    if (++tableDepth == 1) {
      closeLists();
      put("<table>");
    }
  } else if (is(name, "w:tr")) {
    if (tableDepth == 1) {
      headerRow = false;
      put("<tr>");
    }
  } else if (is(name, "w:tblHeader")) {
    if (tableDepth == 1) headerRow = isOn(atts);
  } else if (is(name, "w:tc")) {
    if (tableDepth == 1) {
      put(headerRow ? "<th>" : "<td>");
      cellParagraphs = 0;
    }
  }
}

void DocxToHtml::endDocument(const char* name) {
  if (is(name, "w:t")) {
    inText = false;
  } else if (is(name, "w:rPr")) {
    inRunProps = false;
  } else if (is(name, "w:r")) {
    closeRunTags();
    inRun = false;
  } else if (is(name, "w:pPr")) {
    inParagraphProps = false;
  } else if (is(name, "w:p")) {
    closeParagraph();
    inParagraph = false;
  } else if (is(name, "w:tc")) {
    if (tableDepth == 1) put(headerRow ? "</th>" : "</td>");
  } else if (is(name, "w:tr")) {
    if (tableDepth == 1) put("</tr>");
  } else if (is(name, "w:tbl")) {
    if (tableDepth > 0 && --tableDepth == 0) put("</table>\n");
  } else if (is(name, "w:body")) {
    closeLists();
  }
}

void DocxToHtml::applyParagraphStyle(const char* styleId) {
  const DocxParts::Style* paragraphStyle = styleId ? parts.findStyle(styleId) : nullptr;
  if (!paragraphStyle) return;
  paragraph.headingLevel = paragraphStyle->headingLevel;
  paragraph.bold = paragraphStyle->bold;
  paragraph.italic = paragraphStyle->italic;
  paragraph.align = paragraphStyle->align;
  // w:numPr follows w:pStyle in a paragraph, so a direct list setting still overrides these.
  paragraph.numId = paragraphStyle->numId;
  paragraph.listLevel = paragraphStyle->listLevel;
}

// Paragraph tags are written at the first content, so empty paragraphs leave nothing behind.
void DocxToHtml::openParagraph() {
  if (paragraph.open || !inParagraph) return;
  paragraph.open = true;

  if (tableDepth > 0) {
    paragraph.kind = ParagraphKind::TableCell;
    if (cellParagraphs++ > 0) put("<br />");
    return;
  }

  const char* align = paragraph.align == 'c'   ? " align=\"center\">"
                      : paragraph.align == 'r' ? " align=\"right\">"
                                               : ">";
  if (paragraph.headingLevel > 0) {
    paragraph.kind = ParagraphKind::Heading;
    closeLists();
    const char tag[] = {'<', 'h', static_cast<char>('0' + paragraph.headingLevel), '\0'};
    put(tag);
    put(align);
  } else if (paragraph.numId > 0) {
    paragraph.kind = ParagraphKind::ListItem;
    openListItem();
  } else {
    paragraph.kind = ParagraphKind::Plain;
    closeLists();
    put("<p");
    put(align);
  }
}

void DocxToHtml::closeParagraph() {
  closeRunTags();
  if (!paragraph.open) return;
  paragraph.open = false;
  if (paragraph.kind == ParagraphKind::Heading) {
    const char tag[] = {'<', '/', 'h', static_cast<char>('0' + paragraph.headingLevel), '>', '\n', '\0'};
    put(tag);
  } else if (paragraph.kind == ParagraphKind::Plain) {
    put("</p>\n");
  }
  // A list item stays open until the next item or the end of its list; a cell closes with w:tc.
}

void DocxToHtml::openListItem() {
  const char kind = parts.isBulletList(paragraph.numId, paragraph.listLevel) ? 'u' : 'o';
  const uint8_t wanted = static_cast<uint8_t>(paragraph.listLevel + 1);
  while (listDepth > wanted) closeOneList();
  if (listDepth == wanted) {
    if (listStack[wanted - 1] == kind) {
      put("</li>");
    } else {
      closeOneList();
    }
  }
  // A deeper list opens inside the still-open item of its parent.
  while (listDepth < wanted) {
    listStack[listDepth++] = kind;
    put(kind == 'o' ? "<ol>" : "<ul>");
    if (listDepth < wanted) put("<li>");
  }
  if (kind == 'o') {
    char item[24];
    snprintf(item, sizeof(item), "<li value=\"%u\">", nextListNumber(paragraph.numId, paragraph.listLevel));
    put(item);
  } else {
    put("<li>");
  }
}

uint16_t DocxToHtml::nextListNumber(uint16_t listNumId, uint8_t level) {
  ListCounter* counter = nullptr;
  for (auto& candidate : listCounters) {
    if (candidate.numId == listNumId) counter = &candidate;
  }
  if (!counter) {
    counter = &listCounters[nextListCounter];
    nextListCounter = static_cast<uint8_t>((nextListCounter + 1) % MAX_LIST_COUNTERS);
    *counter = ListCounter();
    counter->numId = listNumId;
  }
  for (uint8_t deeper = static_cast<uint8_t>(level + 1); deeper < MAX_LIST_DEPTH; deeper++) counter->counts[deeper] = 0;
  return ++counter->counts[level];
}

void DocxToHtml::closeOneList() { put(listStack[--listDepth] == 'o' ? "</li></ol>" : "</li></ul>"); }

void DocxToHtml::closeLists() {
  if (listDepth == 0) return;
  while (listDepth > 0) closeOneList();
  put("\n");
}

void DocxToHtml::openRunTags() {
  if (run.tagsOpen) return;
  run.tagsOpen = true;
  if (run.bold) put("<b>");
  if (run.italic) put("<i>");
  if (run.underline) put("<u>");
  if (run.strike) put("<s>");
}

void DocxToHtml::closeRunTags() {
  if (!run.tagsOpen) return;
  run.tagsOpen = false;
  if (run.strike) put("</s>");
  if (run.underline) put("</u>");
  if (run.italic) put("</i>");
  if (run.bold) put("</b>");
}

void DocxToHtml::writeText(std::string_view text) {
  if (!inParagraph || run.hidden) return;
  openParagraph();
  openRunTags();
  putEscaped(text);
}

void DocxToHtml::writeImage(const char* relationshipId) {
  const DocxParts::Image* image = relationshipId ? parts.findImage(relationshipId) : nullptr;
  if (!image || !inParagraph) return;
  openParagraph();
  if (isDisplayableImage(image->target)) {
    put("<img src=\"");
    putEscaped(image->target);
    put("\" alt=\"\"/>");
  } else {
    // Vector formats such as EMF and WMF have no decoder.
    put("[image]");
  }
}
