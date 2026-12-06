#include <gtest/gtest.h>

#include <string>
#include <string_view>

#include "DocxToHtml.h"
#include "Print.h"

namespace {

class StringPrint : public Print {
 public:
  std::string str;
  size_t write(uint8_t b) override {
    str.push_back(static_cast<char>(b));
    return 1;
  }
  size_t write(const uint8_t* buffer, size_t size) override {
    str.append(reinterpret_cast<const char*>(buffer), size);
    return size;
  }
};

const std::string kHeader = std::string("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n") +
                            DocxToHtml::CACHE_VERSION_TAG +
                            "\n<!DOCTYPE html>\n<html>\n<head><title>My &amp; doc</title></head>\n<body>\n";
const std::string kFooter = "\n</body>\n</html>\n";

const char* const kNamespaces =
    " xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\""
    " xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\""
    " xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\""
    " xmlns:v=\"urn:schemas-microsoft-com:vml\""
    " xmlns:mc=\"http://schemas.openxmlformats.org/markup-compatibility/2006\""
    " xmlns:dc=\"http://purl.org/dc/elements/1.1/\"";

bool parse(DocxToHtml::Part part, DocxParts& parts, std::string_view xml, Print* out = nullptr) {
  DocxToHtml parser(part, parts, out, "My & doc");
  // Small writes exercise elements and text that span chunks.
  for (size_t pos = 0; pos < xml.size(); pos += 7) {
    const size_t n = std::min<size_t>(7, xml.size() - pos);
    if (parser.write(reinterpret_cast<const uint8_t*>(xml.data()) + pos, n) != n) return false;
  }
  return parser.finish();
}

// Converts the children of w:body and returns the HTML between the fixed header and footer.
std::string body(std::string_view content, DocxParts parts = {}) {
  StringPrint out;
  const std::string xml = std::string("<?xml version=\"1.0\"?><w:document") + kNamespaces + "><w:body>" +
                          std::string(content) + "</w:body></w:document>";
  EXPECT_TRUE(parse(DocxToHtml::Part::Document, parts, xml, &out));
  EXPECT_EQ(out.str.substr(0, kHeader.size()), kHeader);
  EXPECT_EQ(out.str.substr(out.str.size() - kFooter.size()), kFooter);
  return out.str.substr(kHeader.size(), out.str.size() - kHeader.size() - kFooter.size());
}

std::string p(std::string_view props, std::string_view text) {
  return "<w:p><w:pPr>" + std::string(props) + "</w:pPr><w:r><w:t>" + std::string(text) + "</w:t></w:r></w:p>";
}

DocxParts sampleParts() {
  DocxParts parts;
  EXPECT_TRUE(parse(DocxToHtml::Part::Styles, parts,
                    std::string("<w:styles") + kNamespaces +
                        "><w:docDefaults><w:rPrDefault><w:rPr><w:b/></w:rPr></w:rPrDefault></w:docDefaults>"
                        "<w:style w:type=\"paragraph\" w:styleId=\"Ttulo1\"><w:name w:val=\"heading 1\"/>"
                        "<w:rPr><w:b/></w:rPr></w:style>"
                        "<w:style w:type=\"paragraph\" w:styleId=\"Sub\"><w:name w:val=\"My sub\"/>"
                        "<w:basedOn w:val=\"H2\"/></w:style>"
                        "<w:style w:type=\"paragraph\" w:styleId=\"H2\"><w:name w:val=\"Heading 2\"/></w:style>"
                        "<w:style w:type=\"paragraph\" w:styleId=\"Bullet\"><w:name w:val=\"List Bullet\"/>"
                        "<w:pPr><w:numPr><w:numId w:val=\"1\"/></w:numPr></w:pPr></w:style>"
                        "<w:style w:type=\"paragraph\" w:styleId=\"Quote\"><w:name w:val=\"Quote\"/>"
                        "<w:rPr><w:i/></w:rPr></w:style>"
                        "<w:style w:type=\"character\" w:styleId=\"Strong\"><w:name w:val=\"Strong\"/>"
                        "<w:rPr><w:b/></w:rPr></w:style>"
                        "<w:style w:type=\"table\" w:styleId=\"Grid\"><w:name w:val=\"Grid\"/>"
                        "<w:tblStylePr w:type=\"firstRow\"><w:rPr><w:b/></w:rPr></w:tblStylePr></w:style>"
                        "</w:styles>"));
  parts.resolveStyleInheritance();
  EXPECT_TRUE(parse(DocxToHtml::Part::Numbering, parts,
                    std::string("<w:numbering") + kNamespaces +
                        "><w:abstractNum w:abstractNumId=\"0\">"
                        "<w:lvl w:ilvl=\"0\"><w:numFmt w:val=\"bullet\"/></w:lvl>"
                        "<w:lvl w:ilvl=\"1\"><w:numFmt w:val=\"decimal\"/></w:lvl></w:abstractNum>"
                        "<w:abstractNum w:abstractNumId=\"5\"><w:lvl w:ilvl=\"0\"><w:numFmt w:val=\"decimal\"/></w:lvl>"
                        "</w:abstractNum>"
                        "<w:num w:numId=\"1\"><w:abstractNumId w:val=\"0\"/></w:num>"
                        "<w:num w:numId=\"2\"><w:abstractNumId w:val=\"5\"/></w:num></w:numbering>"));
  EXPECT_TRUE(parse(DocxToHtml::Part::Relationships, parts,
                    "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
                    "<Relationship Id=\"rId1\" Type=\"http://x/officeDocument/2006/relationships/styles\" "
                    "Target=\"styles.xml\"/>"
                    "<Relationship Id=\"rId4\" Type=\"http://x/officeDocument/2006/relationships/image\" "
                    "Target=\"media/image1.PNG\"/>"
                    "<Relationship Id=\"rId5\" Type=\"http://x/officeDocument/2006/relationships/image\" "
                    "Target=\"/word/media/photo 2.jpeg\"/>"
                    "<Relationship Id=\"rId6\" Type=\"http://x/officeDocument/2006/relationships/image\" "
                    "Target=\"media/chart.emf\"/>"
                    "<Relationship Id=\"rId7\" Type=\"http://x/officeDocument/2006/relationships/image\" "
                    "Target=\"http://example.com/a.png\" TargetMode=\"External\"/></Relationships>"));
  return parts;
}

TEST(DocxPartsTest, ReadsStylesListsAndImages) {
  const DocxParts parts = sampleParts();
  ASSERT_NE(parts.findStyle("Ttulo1"), nullptr);
  EXPECT_EQ(parts.findStyle("Ttulo1")->headingLevel, 1);
  EXPECT_EQ(parts.findStyle("Sub")->headingLevel, 2);
  EXPECT_EQ(parts.findStyle("Bullet")->numId, 1);
  EXPECT_TRUE(parts.findStyle("Strong")->bold);
  EXPECT_EQ(parts.findStyle("Grid"), nullptr);  // first-row bold is not the style's own formatting
  EXPECT_EQ(parts.findStyle("Missing"), nullptr);

  EXPECT_TRUE(parts.isBulletList(1, 0));
  EXPECT_FALSE(parts.isBulletList(1, 1));
  EXPECT_FALSE(parts.isBulletList(2, 0));
  EXPECT_TRUE(parts.isBulletList(99, 0));

  ASSERT_EQ(parts.images.size(), 3u);
  EXPECT_EQ(parts.findImage("rId4")->target, "media/image1.PNG");
  EXPECT_EQ(parts.findImage("rId5")->target, "media/photo 2.jpeg");
  EXPECT_EQ(parts.findImage("rId7"), nullptr);
}

TEST(DocxPartsTest, ReadsTitleAndAuthor) {
  DocxParts parts;
  EXPECT_TRUE(parse(DocxToHtml::Part::CoreProperties, parts,
                    std::string("<cp:coreProperties xmlns:cp=\"urn:cp\"") + kNamespaces +
                        "><dc:title>Informe &amp; notas</dc:title><dc:creator>Ana P\xC3\xA9rez</dc:creator>"
                        "<dc:description>ignored</dc:description></cp:coreProperties>"));
  EXPECT_EQ(parts.title, "Informe & notas");
  EXPECT_EQ(parts.author, "Ana P\xC3\xA9rez");
}

TEST(DocxToHtmlTest, ParagraphsAndEscaping) {
  EXPECT_EQ(body(p("", "a &lt; b &amp; c") + "<w:p/>" + p("<w:jc w:val=\"center\"/>", "mid") +
                 p("<w:jc w:val=\"right\"/>", "end")),
            "<p>a &lt; b &amp; c</p>\n<p align=\"center\">mid</p>\n"
            "<p align=\"right\">end</p>\n");
  EXPECT_EQ(body(""), "");
}

TEST(DocxToHtmlTest, RunFormatting) {
  EXPECT_EQ(body("<w:p><w:r><w:rPr><w:b/><w:i/></w:rPr><w:t>bi</w:t></w:r>"
                 "<w:r><w:t xml:space=\"preserve\"> plain </w:t></w:r>"
                 "<w:r><w:rPr><w:u w:val=\"single\"/><w:strike/></w:rPr><w:t>us</w:t></w:r>"
                 "<w:r><w:rPr><w:b w:val=\"0\"/><w:u w:val=\"none\"/></w:rPr><w:t>off</w:t></w:r>"
                 "<w:r><w:rPr><w:rStyle w:val=\"Strong\"/></w:rPr><w:t>strong</w:t></w:r></w:p>",
                 sampleParts()),
            "<p><b><i>bi</i></b> plain <u><s>us</s></u>off<b>strong</b></p>\n");
}

TEST(DocxToHtmlTest, BreaksTabsAndHiddenText) {
  EXPECT_EQ(body("<w:p><w:r><w:t>a</w:t><w:tab/><w:t>b</w:t><w:br/><w:t>c</w:t><w:br w:type=\"page\"/>"
                 "<w:noBreakHyphen/><w:t>d</w:t></w:r><w:r><w:rPr><w:vanish/></w:rPr><w:t>secret</w:t></w:r></w:p>"),
            "<p>a b<br />c-d</p>\n");
}

TEST(DocxToHtmlTest, HeadingsComeFromTheStyleName) {
  const DocxParts parts = sampleParts();
  EXPECT_EQ(body(p("<w:pStyle w:val=\"Ttulo1\"/>", "T\xC3\xADtulo") + p("<w:pStyle w:val=\"Sub\"/>", "Sub") +
                     p("<w:pStyle w:val=\"Quote\"/>", "said") + p("<w:pStyle w:val=\"Unknown\"/>", "x"),
                 parts),
            "<h1>T\xC3\xADtulo</h1>\n<h2>Sub</h2>\n<p><i>said</i></p>\n<p>x</p>\n");
}

TEST(DocxToHtmlTest, Lists) {
  const auto item = [](int numId, int level, std::string_view text) {
    return p("<w:numPr><w:ilvl w:val=\"" + std::to_string(level) + "\"/><w:numId w:val=\"" + std::to_string(numId) +
                 "\"/></w:numPr>",
             text);
  };
  EXPECT_EQ(body(item(1, 0, "a") + item(1, 0, "b") + item(1, 1, "b1") + item(1, 1, "b2") + item(1, 0, "c") +
                     item(2, 0, "one") + p("", "after") + p("<w:pStyle w:val=\"Bullet\"/>", "styled") +
                     p("<w:pStyle w:val=\"Bullet\"/><w:numPr><w:numId w:val=\"0\"/></w:numPr>", "none"),
                 sampleParts()),
            "<ul><li>a</li><li>b<ol><li value=\"1\">b1</li><li value=\"2\">b2</li></ol></li><li>c</li></ul>"
            "<ol><li value=\"1\">one</li></ol>\n<p>after</p>\n<ul><li>styled</li></ul>\n<p>none</p>\n");
  EXPECT_EQ(body(item(1, 0, "last"), sampleParts()), "<ul><li>last</li></ul>\n");
}

TEST(DocxToHtmlTest, NumberedListsKeepCountingAfterOtherContent) {
  const auto step = [](int numId, int level, std::string_view text) {
    return p("<w:numPr><w:ilvl w:val=\"" + std::to_string(level) + "\"/><w:numId w:val=\"" + std::to_string(numId) +
                 "\"/></w:numPr>",
             text);
  };
  DocxParts parts = sampleParts();
  parts.lists.push_back({3, 5});  // a second numbered list
  EXPECT_EQ(
      body(step(2, 0, "one") + p("", "note") + step(2, 0, "two") + step(3, 0, "other") + step(2, 0, "three"), parts),
      "<ol><li value=\"1\">one</li></ol>\n<p>note</p>\n"
      "<ol><li value=\"2\">two</li><li value=\"1\">other</li><li value=\"3\">three</li></ol>\n");
}

TEST(DocxToHtmlTest, AlignmentFromStyleAndDirectOverride) {
  DocxParts parts;
  EXPECT_TRUE(parse(DocxToHtml::Part::Styles, parts,
                    std::string("<w:styles") + kNamespaces +
                        "><w:style w:styleId=\"Mid\"><w:name w:val=\"Mid\"/><w:pPr><w:jc w:val=\"center\"/></w:pPr>"
                        "</w:style><w:style w:styleId=\"Child\"><w:basedOn w:val=\"Mid\"/></w:style>"
                        "<w:style w:styleId=\"Plain\"><w:name w:val=\"Plain\"/></w:style></w:styles>"));
  parts.resolveStyleInheritance();
  EXPECT_EQ(parts.findStyle("Plain"), nullptr);
  EXPECT_EQ(
      body(p("<w:pStyle w:val=\"Child\"/>", "a") + p("<w:pStyle w:val=\"Mid\"/><w:jc w:val=\"both\"/>", "b"), parts),
      "<p align=\"center\">a</p>\n<p>b</p>\n");
}

TEST(DocxToHtmlTest, Tables) {
  EXPECT_EQ(
      body("<w:tbl><w:tblPr/><w:tr><w:trPr><w:tblHeader/></w:trPr>"
           "<w:tc><w:p><w:r><w:t>H1</w:t></w:r></w:p></w:tc><w:tc><w:p><w:r><w:t>H2</w:t></w:r></w:p></w:tc></w:tr>"
           "<w:tr><w:tc><w:p><w:r><w:rPr><w:b/></w:rPr><w:t>a</w:t></w:r></w:p><w:p/>"
           "<w:p><w:r><w:t>b</w:t></w:r></w:p></w:tc>"
           "<w:tc><w:tbl><w:tr><w:tc><w:p><w:r><w:t>in</w:t></w:r></w:p></w:tc></w:tr></w:tbl>"
           "<w:p><w:r><w:t>out</w:t></w:r></w:p></w:tc></w:tr></w:tbl>" +
           p("", "after")),
      "<table><tr><th>H1</th><th>H2</th></tr><tr><td><b>a</b><br />b</td><td>in<br />out</td></tr></table>\n"
      "<p>after</p>\n");
}

TEST(DocxToHtmlTest, Images) {
  EXPECT_EQ(body("<w:p><w:r><w:drawing><a:graphic><a:blip r:embed=\"rId4\"/></a:graphic></w:drawing></w:r></w:p>"
                 "<w:p><w:r><w:pict><v:shape><v:imagedata r:id=\"rId5\"/></v:shape></w:pict></w:r>"
                 "<w:r><w:drawing><a:blip r:embed=\"rId6\"/></w:drawing></w:r>"
                 "<w:r><w:drawing><a:blip r:embed=\"rId7\"/><a:blip r:embed=\"nope\"/></w:drawing></w:r></w:p>",
                 sampleParts()),
            "<p><img src=\"media/image1.PNG\" alt=\"\"/></p>\n"
            "<p><img src=\"media/photo 2.jpeg\" alt=\"\"/>[image]</p>\n");
}

TEST(DocxToHtmlTest, SkipsContentThatIsNotBodyText) {
  EXPECT_EQ(body("<w:p><w:pPr><w:pPrChange><w:pPr><w:jc w:val=\"center\"/></w:pPr></w:pPrChange>"
                 "<w:rPr><w:b/></w:rPr></w:pPr>"
                 "<w:r><w:t>kept</w:t></w:r>"
                 "<w:del><w:r><w:delText>deleted</w:delText></w:r></w:del>"
                 "<w:moveFrom><w:r><w:t>moved</w:t></w:r></w:moveFrom>"
                 "<w:ins><w:r><w:t> added</w:t></w:r></w:ins>"
                 "<w:hyperlink r:id=\"rId9\"><w:r><w:t> link</w:t></w:r></w:hyperlink>"
                 "<w:r><w:fldChar w:fldCharType=\"begin\"/><w:instrText>PAGE</w:instrText></w:r>"
                 "<mc:AlternateContent><mc:Choice><w:r><w:t> choice</w:t></w:r></mc:Choice>"
                 "<mc:Fallback><w:r><w:t> fallback</w:t></w:r></mc:Fallback></mc:AlternateContent>"
                 "<w:r><w:pict><v:textbox><w:txbxContent><w:p><w:r><w:t>box</w:t></w:r></w:p></w:txbxContent>"
                 "</v:textbox></w:pict></w:r>"
                 "<w:r><w:t> end</w:t></w:r></w:p>"
                 "<w:sectPr><w:pgSz w:w=\"1\"/></w:sectPr>"),
            "<p>kept added link choice end</p>\n");
}

TEST(DocxToHtmlTest, ReportsBrokenXml) {
  DocxParts parts;
  StringPrint out;
  EXPECT_FALSE(parse(DocxToHtml::Part::Document, parts, "<w:document><w:body><w:p></w:body>", &out));
}

}  // namespace
