#include "TxtToHtml.h"

#include <FsHelpers.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {

constexpr size_t IN_BUF_SIZE = 8192;
constexpr size_t OUT_BUF_SIZE = 8192;
// Markdown borrows this much of the input buffer to hold one line.
constexpr size_t MD_LINE_SIZE = IN_BUF_SIZE / 2;
constexpr int MD_MAX_INLINE_DEPTH = 4;
constexpr int MD_MAX_FRONT_MATTER_LINES = 64;

struct HtmlOut {
  Print& out;
  uint8_t* buf;
  size_t pos = 0;
  bool ok = true;

  void flush() {
    if (pos > 0) {
      ok = ok && out.write(buf, pos) == pos;
      pos = 0;
    }
  }
  void byte(uint8_t b) {
    buf[pos++] = b;
    if (pos == OUT_BUF_SIZE) flush();
  }
  void str(std::string_view s) {
    for (const char c : s) byte(static_cast<uint8_t>(c));
  }
  void escaped(std::string_view s) {
    TxtToHtml::streamEscapedHtml([this](std::string_view fragment) { str(fragment); }, s);
  }
};

bool isSpace(char c) { return c == ' ' || c == '\t'; }

bool isWordChar(char c) {
  const auto u = static_cast<unsigned char>(c);
  return u >= 128 || (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9');
}

bool isAsciiPunct(char c) {
  const auto u = static_cast<unsigned char>(c);
  return u > 0x20 && u < 0x7F && !isWordChar(c);
}

std::string_view trim(std::string_view s) {
  while (!s.empty() && isSpace(s.front())) s.remove_prefix(1);
  while (!s.empty() && isSpace(s.back())) s.remove_suffix(1);
  return s;
}

bool startsWith(std::string_view s, std::string_view prefix) { return s.substr(0, prefix.size()) == prefix; }

// Position of the closing run of `width` markers in `text`, which starts with the opening run.
size_t findEmphasisClose(std::string_view text, char marker, size_t width) {
  for (size_t pos = width + 1; pos + width <= text.size(); ++pos) {
    if (text[pos] == '\\') {
      ++pos;
      continue;
    }
    if (text[pos] != marker || text[pos - 1] == marker || text[pos - 1] == ' ') continue;
    size_t run = 1;
    while (pos + run < text.size() && text[pos + run] == marker) ++run;
    if (run == width && (marker != '_' || pos + run == text.size() || !isWordChar(text[pos + run]))) return pos;
    pos += run - 1;
  }
  return std::string_view::npos;
}

// Parses "[label](target)" at the start of `text`. Returns the consumed length, or 0.
size_t parseLink(std::string_view text, std::string_view& label, std::string_view& target) {
  int depth = 0;
  size_t close = 0;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '\\') {
      ++i;
    } else if (text[i] == '[') {
      ++depth;
    } else if (text[i] == ']' && --depth == 0) {
      close = i;
      break;
    }
  }
  if (close == 0 || close + 1 >= text.size() || text[close + 1] != '(') return 0;
  depth = 0;
  for (size_t i = close + 1; i < text.size(); ++i) {
    if (text[i] == '(') {
      ++depth;
    } else if (text[i] == ')' && --depth == 0) {
      label = text.substr(1, close - 1);
      target = text.substr(close + 2, i - close - 2);
      return i + 1;
    }
  }
  return 0;
}

void writeInline(HtmlOut& o, std::string_view text, int depth) {
  char previous = ' ';
  size_t i = 0;
  while (i < text.size()) {
    const char c = text[i];
    const std::string_view rest = text.substr(i);

    if (c == '\\' && rest.size() > 1 && isAsciiPunct(rest[1])) {
      o.escaped(rest.substr(1, 1));
      previous = rest[1];
      i += 2;
      continue;
    }

    if (c == '`') {
      size_t run = 1;
      while (run < rest.size() && rest[run] == '`') ++run;
      const size_t close = rest.find(rest.substr(0, run), run);
      if (close != std::string_view::npos) {
        std::string_view code = rest.substr(run, close - run);
        if (code.size() > 2 && code.front() == ' ' && code.back() == ' ') code = code.substr(1, code.size() - 2);
        o.str("<code>");
        o.escaped(code);
        o.str("</code>");
        i += close + run;
      } else {
        o.escaped(rest.substr(0, run));
        i += run;
      }
      previous = '`';
      continue;
    }

    if (depth < MD_MAX_INLINE_DEPTH) {
      if (startsWith(rest, "[[")) {
        // Wiki link: show the alias, or the note name.
        const size_t close = rest.find("]]", 2);
        if (close != std::string_view::npos && close > 2) {
          std::string_view name = rest.substr(2, close - 2);
          const size_t bar = name.find('|');
          if (bar != std::string_view::npos) name.remove_prefix(bar + 1);
          o.escaped(name);
          previous = ']';
          i += close + 2;
          continue;
        }
      }

      const bool image = c == '!' && rest.size() > 1 && rest[1] == '[';
      if (image || c == '[') {
        std::string_view label, target;
        const size_t consumed = parseLink(rest.substr(image ? 1 : 0), label, target);
        if (consumed > 0) {
          if (!label.empty()) {
            writeInline(o, label, depth + 1);
          } else if (!image) {
            o.escaped(target);
          }
          previous = ')';
          i += consumed + (image ? 1 : 0);
          continue;
        }
      }

      if (c == '*' || c == '_' || c == '~') {
        size_t run = 1;
        while (run < rest.size() && rest[run] == c) ++run;
        const size_t width = c == '~' ? 2 : std::min<size_t>(run, 3);
        const bool canOpen = run >= width && rest.size() > width && rest[width] != ' ' && rest[width] != c &&
                             (c != '_' || !isWordChar(previous));
        const size_t close = canOpen ? findEmphasisClose(rest, c, width) : std::string_view::npos;
        if (close != std::string_view::npos) {
          static constexpr const char* OPEN[] = {"<i>", "<b>", "<b><i>"};
          static constexpr const char* CLOSE[] = {"</i>", "</b>", "</i></b>"};
          o.str(c == '~' ? "<del>" : OPEN[width - 1]);
          writeInline(o, rest.substr(width, close - width), depth + 1);
          o.str(c == '~' ? "</del>" : CLOSE[width - 1]);
          previous = c;
          i += close + width;
          continue;
        }
        const size_t literal = std::min(run, width);
        o.escaped(rest.substr(0, literal));
        previous = c;
        i += literal;
        continue;
      }
    }

    o.escaped(rest.substr(0, 1));
    previous = c;
    ++i;
  }
}

// Converts Markdown to XHTML one line at a time. Memory use does not depend on the file size:
// a line longer than the buffer is handled in pieces, which only breaks inline spans that cross a piece.
class MarkdownWriter {
 public:
  MarkdownWriter(HtmlOut& o, char* lineBuf) : o(o), lineBuf(lineBuf) {}

  void append(const uint8_t* bytes, size_t n) {
    if (lineSize + n > MD_LINE_SIZE) splitLongLine();
    memcpy(lineBuf + lineSize, bytes, n);
    lineSize += n;
  }

  void endLine() {
    const std::string_view text(lineBuf, lineSize);
    if (partial) {
      continueLine(text, tightJoin);
    } else {
      line(text);
    }
    lineSize = 0;
    partial = false;
  }

  void finish() {
    if (lineSize > 0 || partial) endLine();
    closeBlock();
  }

 private:
  enum class Block : uint8_t { None, Paragraph, Unordered, Ordered, Quote, Table, Code, FrontMatter };
  enum class Join : uint8_t { None, Space, Break };

  HtmlOut& o;
  char* lineBuf;
  size_t lineSize = 0;
  bool partial = false;    // the buffer holds a later piece of a long line
  bool tightJoin = false;  // that piece continues a word
  Block block = Block::None;
  Join join = Join::None;
  bool firstLine = true;
  char fenceChar = '`';
  int blockLines = 0;  // code lines, table rows or front matter lines so far
  // Number of the next ordered item, 0 to take it from the source. Blank lines and nested
  // bullets close the <ol>, so the count is kept here until other content ends the list.
  unsigned orderedNext = 0;

  void splitLongLine() {
    size_t split = lineSize;
    while (split > MD_LINE_SIZE / 2 && lineBuf[split - 1] != ' ') --split;
    const bool atSpace = split > MD_LINE_SIZE / 2;
    const size_t head = atSpace ? split - 1 : lineSize;
    const size_t tailStart = atSpace ? split : lineSize;

    const std::string_view text(lineBuf, head);
    if (partial) {
      continueLine(text, tightJoin);
    } else {
      line(text);
    }
    partial = true;
    tightJoin = !atSpace;
    memmove(lineBuf, lineBuf + tailStart, lineSize - tailStart);
    lineSize -= tailStart;
  }

  void closeBlock() {
    static constexpr const char* CLOSE[] = {
        "", "</p>\n", "</li></ul>\n", "</li></ol>\n", "</blockquote>\n", "</table>\n", "</pre>\n", ""};
    o.str(CLOSE[static_cast<size_t>(block)]);
    block = Block::None;
    join = Join::None;
  }

  // Keeps indentation and runs of spaces, as the plain-text path does.
  void writeLiteral(std::string_view text) {
    bool leading = true, previousSpace = false;
    for (const char c : text) {
      if (c == ' ' && (leading || previousSpace)) {
        o.str("&#160;");
      } else {
        o.escaped(std::string_view(&c, 1));
      }
      leading = leading && c == ' ';
      previousSpace = c == ' ';
    }
  }

  // Appends text to the open block. Two trailing spaces ask for a line break.
  void writeText(std::string_view raw) {
    const bool hardBreak = raw.size() > 2 && raw.substr(raw.size() - 2) == "  ";
    const std::string_view text = trim(raw);
    if (!text.empty()) {
      if (join == Join::Space) o.byte(' ');
      if (join == Join::Break) o.str("<br />");
      writeInline(o, text, 0);
    }
    join = hardBreak ? Join::Break : text.empty() ? join : Join::Space;
  }

  void continueLine(std::string_view text, bool tight) {
    if (block == Block::FrontMatter) return;
    if (block == Block::Code) {
      writeLiteral(text);
      return;
    }
    if (block == Block::None || block == Block::Table) {
      closeBlock();
      o.str("<p>");
      block = Block::Paragraph;
    }
    if (tight) join = Join::None;
    writeText(text);
  }

  // `number` is the one written in the source, 0 for a bullet.
  void openItem(Block kind, std::string_view text, unsigned number) {
    if (block == kind) {
      o.str("</li>");
    } else {
      closeBlock();
      o.str(kind == Block::Ordered ? "<ol>" : "<ul>");
      block = kind;
    }
    if (kind == Block::Ordered) {
      if (orderedNext == 0) orderedNext = number > 0 ? number : 1;
      char item[24];
      snprintf(item, sizeof(item), "<li value=\"%u\">", orderedNext++);
      o.str(item);
    } else {
      o.str("<li>");
    }
    join = Join::None;
    writeText(text);
  }

  void tableRow(std::string_view text) {
    if (block != Block::Table) {
      closeBlock();
      o.str("<table>");
      block = Block::Table;
      blockLines = 0;
    }
    if (text.find_first_not_of("|-: ") == std::string_view::npos && text.find('-') != std::string_view::npos) return;

    text.remove_prefix(1);
    if (!text.empty() && text.back() == '|' && (text.size() < 2 || text[text.size() - 2] != '\\')) {
      text.remove_suffix(1);
    }
    const char* open = blockLines == 0 ? "<th>" : "<td>";
    const char* close = blockLines == 0 ? "</th>" : "</td>";
    o.str("<tr>");
    size_t start = 0;
    for (size_t i = 0; i <= text.size(); ++i) {
      if (i + 1 < text.size() && text[i] == '\\') {
        ++i;
        continue;
      }
      if (i >= text.size() || text[i] == '|') {
        o.str(open);
        writeInline(o, trim(text.substr(start, std::min(i, text.size()) - start)), 0);
        o.str(close);
        start = i + 1;
      }
    }
    o.str("</tr>");
    ++blockLines;
  }

  void line(std::string_view raw) {
    const bool first = firstLine;
    firstLine = false;
    const std::string_view text = trim(raw);

    if (block == Block::FrontMatter) {
      if (text == "---" || text == "..." || ++blockLines >= MD_MAX_FRONT_MATTER_LINES) block = Block::None;
      return;
    }

    if (block == Block::Code) {
      if (text.size() >= 3 && text.find_first_not_of(fenceChar) == std::string_view::npos) {
        closeBlock();
        return;
      }
      if (blockLines++ > 0) o.str("<br />");
      writeLiteral(raw);
      return;
    }

    if (text.empty()) {
      closeBlock();
      return;
    }

    if (first && text == "---") {
      block = Block::FrontMatter;
      blockLines = 0;
      return;
    }

    if (startsWith(text, "```") || startsWith(text, "~~~")) {
      closeBlock();
      orderedNext = 0;
      o.str("<pre>");
      block = Block::Code;
      fenceChar = text.front();
      blockLines = 0;
      return;
    }

    size_t level = 0;
    while (level < text.size() && text[level] == '#') ++level;
    if (level >= 1 && level <= 6 && level < text.size() && text[level] == ' ') {
      std::string_view title = trim(text.substr(level));
      const size_t end = title.find_last_not_of('#');
      if (end != std::string_view::npos && end + 1 < title.size() && title[end] == ' ')
        title = trim(title.substr(0, end));
      char tag[] = "<h1>";
      tag[2] = static_cast<char>('0' + level);
      closeBlock();
      orderedNext = 0;
      o.str(tag);
      writeInline(o, title, 0);
      o.str("</");
      o.str(std::string_view(tag + 1, 3));
      o.byte('\n');
      return;
    }

    const char mark = text.front();
    if ((mark == '-' || mark == '*' || mark == '_') && std::count(text.begin(), text.end(), mark) >= 3 &&
        text.find_first_not_of(mark == '-'   ? " -"
                               : mark == '*' ? " *"
                                             : " _") == std::string_view::npos) {
      closeBlock();
      orderedNext = 0;
      o.str("<hr />\n");
      return;
    }

    if (mark == '|') {
      orderedNext = 0;
      tableRow(text);
      return;
    }

    if (mark == '>') {
      orderedNext = 0;
      std::string_view quoted = text;
      while (!quoted.empty() && (quoted.front() == '>' || quoted.front() == ' ')) quoted.remove_prefix(1);
      if (block != Block::Quote) {
        closeBlock();
        o.str("<blockquote style=\"margin-left: 1em\">");
        block = Block::Quote;
      }
      if (quoted.empty()) {
        if (join != Join::None) join = Join::Break;
      } else {
        writeText(quoted);
      }
      return;
    }

    if (text.size() > 2 && (mark == '-' || mark == '*' || mark == '+') && text[1] == ' ') {
      // An indented bullet is a sub-item, so the numbered list around it counts on afterwards.
      const bool indented = raw[0] == '\t' || (raw[0] == ' ' && raw[1] == ' ');
      if (!indented) orderedNext = 0;
      openItem(Block::Unordered, text.substr(2), 0);
      return;
    }

    size_t digits = 0;
    while (digits < text.size() && text[digits] >= '0' && text[digits] <= '9') ++digits;
    if (digits >= 1 && digits <= 9 && digits + 2 < text.size() && (text[digits] == '.' || text[digits] == ')') &&
        text[digits + 1] == ' ') {
      unsigned number = 0;
      for (size_t i = 0; i < digits; ++i) number = number * 10 + static_cast<unsigned>(text[i] - '0');
      openItem(Block::Ordered, text.substr(digits + 2), number);
      return;
    }

    if (block == Block::None || block == Block::Table) {
      closeBlock();
      orderedNext = 0;
      o.str("<p>");
      block = Block::Paragraph;
    }
    writeText(raw);
  }
};

}  // namespace

const char* TxtToHtml::cacheVersionTag(std::string_view filename) {
  return FsHelpers::hasMarkdownExtension(filename) ? "<!-- MD_CACHE_VERSION: 3 -->" : "<!-- TXT_CACHE_VERSION: 2 -->";
}

size_t TxtToHtml::escapedHtmlSize(const std::string_view text) {
  size_t size = 0;
  for (const char c : text) {
    size += c == '&' ? 5 : (c == '<' || c == '>') ? 4 : 1;
  }
  return size;
}

void TxtToHtml::appendEscapedHtml(std::string& out, const std::string_view text) {
  TxtToHtml::streamEscapedHtml([&out](std::string_view fragment) { out.append(fragment); }, text);
}

bool TxtToHtml::stream(std::string_view filename, void* readerCtx, int (*readFn)(void* ctx, uint8_t* buf, size_t size),
                       Print& out) {
  auto inBuf = makeUniqueNoThrow<uint8_t[]>(IN_BUF_SIZE);
  auto outBuf = makeUniqueNoThrow<uint8_t[]>(OUT_BUF_SIZE);
  if (!inBuf || !outBuf) {
    LOG_ERR("TXT", "OOM: TXT/MD HTML streaming buffers");
    return false;
  }

  HtmlOut o{out, outBuf.get()};

  o.str("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n");
  o.str(cacheVersionTag(filename));
  o.byte('\n');
  o.str("<!DOCTYPE html>\n<html>\n<head><title>");
  o.escaped(FsHelpers::getFileNameWithoutExtension(filename));
  o.str("</title></head>\n<body>\n");

  const bool markdown = FsHelpers::hasMarkdownExtension(filename);
  const size_t readSize = markdown ? IN_BUF_SIZE - MD_LINE_SIZE : IN_BUF_SIZE;
  MarkdownWriter md(o, reinterpret_cast<char*>(inBuf.get() + readSize));

  bool isStart = true;
  bool atLineStart = true;
  size_t pendingSpaces = 0;
  int bytesRead = 0;

  // The output is declared UTF-8 and expat stops at the first byte that is not
  // valid UTF-8 or not an XML character, so a sequence is only copied once it
  // is complete and valid; anything else becomes U+FFFD. Sequences may span reads.
  uint8_t seq[4];
  size_t seqLen = 0;
  size_t seqNeed = 0;
  uint32_t cp = 0;
  auto writeChar = [&](const uint8_t* bytes, size_t n) {
    if (markdown) {
      md.append(bytes, n);
    } else {
      for (size_t k = 0; k < n; k++) o.byte(bytes[k]);
    }
  };
  auto writeReplacement = [&]() { writeChar(reinterpret_cast<const uint8_t*>("\xEF\xBF\xBD"), 3); };
  auto abandonSequence = [&]() {
    if (seqNeed > 0) writeReplacement();
    seqLen = seqNeed = 0;
  };

  while ((bytesRead = readFn(readerCtx, inBuf.get(), readSize)) > 0) {
    int startIdx = 0;
    if (isStart) {
      isStart = false;
      if (bytesRead >= 3 && inBuf[0] == 0xEF && inBuf[1] == 0xBB && inBuf[2] == 0xBF) {
        startIdx = 3;
      }
    }

    for (int i = startIdx; i < bytesRead; i++) {
      uint8_t b = inBuf[i];
      if (seqNeed > 0) {
        if ((b & 0xC0) == 0x80) {
          seq[seqLen++] = b;
          cp = (cp << 6) | (b & 0x3F);
          if (seqLen == seqNeed) {
            const uint32_t minimum = seqNeed == 2 ? 0x80 : seqNeed == 3 ? 0x800 : 0x10000;
            const bool valid =
                cp >= minimum && cp <= 0x10FFFF && !(cp >= 0xD800 && cp <= 0xDFFF) && cp != 0xFFFE && cp != 0xFFFF;
            if (valid) {
              writeChar(seq, seqLen);
            } else {
              writeReplacement();
            }
            seqLen = seqNeed = 0;
          }
          continue;
        }
        abandonSequence();  // then handle `b` on its own
      }
      if (b == '\r') continue;

      if (markdown) {
        if (b == '\n') {
          md.endLine();
          continue;
        }
        if (b < 0x80) {
          const uint8_t c = b < 0x20 && b != '\t' ? ' ' : b;
          md.append(&c, 1);
          continue;
        }
      } else {
        if (b == '\n') {
          pendingSpaces = 0;
          o.str("<br />");
          atLineStart = true;
          continue;
        }

        if (b == ' ') {
          if (atLineStart) {
            o.str("&#160;");
          } else {
            pendingSpaces++;
          }
          continue;
        }

        if (pendingSpaces > 0) {
          for (size_t s = 0; s < pendingSpaces - 1; s++) {
            o.str("&#160;");
          }
          o.byte(' ');
          pendingSpaces = 0;
        }
        atLineStart = false;

        if (b == '&' || b == '<' || b == '>') {
          const char special = static_cast<char>(b);
          o.escaped(std::string_view(&special, 1));
          continue;
        }
        if (b < 0x80) {
          o.byte(b < 0x20 && b != '\t' ? ' ' : b);
          continue;
        }
      }

      if (b >= 0xC2 && b <= 0xF4) {
        seq[0] = b;
        seqLen = 1;
        seqNeed = b <= 0xDF ? 2 : b <= 0xEF ? 3 : 4;
        cp = b & (b <= 0xDF ? 0x1F : b <= 0xEF ? 0x0F : 0x07);
      } else {
        writeReplacement();
      }
    }
  }
  abandonSequence();

  if (bytesRead < 0) {
    LOG_ERR("TXT", "Read error while streaming TXT/MD: %.*s", static_cast<int>(filename.size()), filename.data());
    return false;
  }

  if (markdown) md.finish();

  o.str("\n</body>\n</html>\n");
  o.flush();
  if (!o.ok) {
    LOG_ERR("TXT", "Failed to stream complete HTML (write error or disk full)");
    return false;
  }
  return true;
}

bool TxtToHtml::stream(std::string_view filename, std::string_view content, Print& out) {
  struct ViewReader {
    std::string_view s;
    size_t pos = 0;
  } reader{content, 0};

  return stream(
      filename, &reader,
      [](void* ctx, uint8_t* buf, size_t size) -> int {
        auto* r = static_cast<ViewReader*>(ctx);
        if (r->pos >= r->s.size()) return 0;
        const size_t n = std::min(size, r->s.size() - r->pos);
        memcpy(buf, r->s.data() + r->pos, n);
        r->pos += n;
        return static_cast<int>(n);
      },
      out);
}
