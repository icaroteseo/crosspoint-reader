#pragma once

#include <Print.h>
#include <expat.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// Lookups read from the small parts of a .docx before its document part is converted.
struct DocxParts {
  struct Image {
    std::string id;
    std::string target;  // relative to word/
  };
  struct Style {
    std::string id;
    std::string basedOn;
    uint8_t headingLevel = 0;  // 1-6, 0 for none
    uint8_t listLevel = 0;
    uint16_t numId = 0;  // 0 for none
    bool bold = false;
    bool italic = false;
    char align = 0;  // 'c' or 'r'
  };
  struct BulletLevel {
    uint16_t abstractId;
    uint8_t level;
  };
  struct ListRef {
    uint16_t numId;
    uint16_t abstractId;
  };

  std::vector<Image> images;
  std::vector<Style> styles;
  std::vector<BulletLevel> bulletLevels;
  std::vector<ListRef> lists;
  std::string title;
  std::string author;

  const Image* findImage(std::string_view id) const;
  const Style* findStyle(std::string_view id) const;
  // Unknown lists count as bulleted: a wrong bullet reads better than a wrong number.
  bool isBulletList(uint16_t numId, uint8_t level) const;
  // Copies heading, list and emphasis settings down from base styles. Call once after the styles part.
  void resolveStyleInheritance();
};

// Parses one part of a .docx as its XML is written to this object. The document part is
// converted to XHTML for the EPUB chapter parser; the other parts only fill DocxParts.
class DocxToHtml final : public Print {
 public:
  enum class Part : uint8_t { Relationships, Styles, Numbering, CoreProperties, Document };

  static constexpr const char* CACHE_VERSION_TAG = "<!-- DOCX_CACHE_VERSION: 3 -->";

  // `html` and `title` are used by Part::Document only.
  DocxToHtml(Part part, DocxParts& parts, Print* html = nullptr, std::string_view title = {});
  ~DocxToHtml() override;
  DocxToHtml(const DocxToHtml&) = delete;
  DocxToHtml& operator=(const DocxToHtml&) = delete;

  size_t write(uint8_t b) override;
  // Returns 0 once the XML is not well formed, so the caller stops feeding it.
  size_t write(const uint8_t* data, size_t size) override;
  // Ends the input. False when the XML was not well formed or the output could not be written.
  bool finish();

 private:
  enum class ParagraphKind : uint8_t { Plain, Heading, ListItem, TableCell };
  static constexpr uint8_t MAX_LIST_DEPTH = 9;

  struct Paragraph {
    bool open = false;
    ParagraphKind kind = ParagraphKind::Plain;
    uint8_t headingLevel = 0;
    uint8_t listLevel = 0;
    uint16_t numId = 0;
    bool bold = false;
    bool italic = false;
    char align = 0;  // 'c' or 'r'
  };
  struct Run {
    bool bold = false;
    bool italic = false;
    bool underline = false;
    bool strike = false;
    bool hidden = false;
    bool tagsOpen = false;
  };

  Part part;
  DocxParts& parts;
  Print* html;
  XML_Parser parser = nullptr;
  std::unique_ptr<uint8_t[]> outBuf;
  size_t outPos = 0;
  bool ok = true;
  int skipDepth = 0;  // >0 inside a subtree that is not converted

  // Part::Document
  Paragraph paragraph;
  Run run;
  bool inParagraph = false;
  bool inParagraphProps = false;
  bool inRun = false;
  bool inRunProps = false;
  bool inText = false;
  int tableDepth = 0;
  bool headerRow = false;
  int cellParagraphs = 0;
  char listStack[MAX_LIST_DEPTH] = {};  // 'o' or 'u' per open list
  uint8_t listDepth = 0;
  // Item numbers per numbered list, so a list interrupted by a paragraph, picture or table
  // counts on afterwards. Only the most recently started lists are remembered.
  struct ListCounter {
    uint16_t numId = 0;
    uint16_t counts[MAX_LIST_DEPTH] = {};
  };
  static constexpr uint8_t MAX_LIST_COUNTERS = 8;
  ListCounter listCounters[MAX_LIST_COUNTERS];
  uint8_t nextListCounter = 0;

  // Part::Styles, Part::Numbering, Part::CoreProperties
  DocxParts::Style style;
  bool inStyle = false;
  int abstractId = -1;
  int listLevel = -1;
  int numId = -1;
  std::string* coreField = nullptr;

  static void XMLCALL onStart(void* self, const XML_Char* name, const XML_Char** atts);
  static void XMLCALL onEnd(void* self, const XML_Char* name);
  static void XMLCALL onText(void* self, const XML_Char* text, int len);

  void startDocument(const char* name, const XML_Char** atts);
  void endDocument(const char* name);
  void startRelationships(const char* name, const XML_Char** atts);
  void startStyles(const char* name, const XML_Char** atts);
  void startNumbering(const char* name, const XML_Char** atts);

  void put(std::string_view s);
  void putEscaped(std::string_view s);
  void flush();

  void applyParagraphStyle(const char* styleId);
  void openParagraph();
  void closeParagraph();
  void openListItem();
  uint16_t nextListNumber(uint16_t numId, uint8_t level);
  void closeOneList();
  void closeLists();
  void openRunTags();
  void closeRunTags();
  void writeText(std::string_view text);
  void writeImage(const char* relationshipId);
};
