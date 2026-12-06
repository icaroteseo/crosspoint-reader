#include <gtest/gtest.h>

#include <string>
#include <string_view>

#include "Print.h"
#include "TxtToHtml.h"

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

const std::string kHeader =
    "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
    "<!-- TXT_CACHE_VERSION: 2 -->\n"
    "<!DOCTYPE html>\n<html>\n<head><title>test</title></head>\n<body>\n";
const std::string kFooter = "\n</body>\n</html>\n";

std::string convert(std::string_view content) {
  StringPrint out;
  EXPECT_TRUE(TxtToHtml::stream("test.txt", content, out));
  return out.str;
}

TEST(TxtToHtmlTest, LeadingSpacesIndentation) {
  EXPECT_EQ(convert("  two spaces"), kHeader + "&#160;&#160;two spaces" + kFooter);
  EXPECT_EQ(convert("    four spaces"), kHeader + "&#160;&#160;&#160;&#160;four spaces" + kFooter);
  EXPECT_EQ(convert("Line 1\n   three spaces"), kHeader + "Line 1<br />&#160;&#160;&#160;three spaces" + kFooter);
}

TEST(TxtToHtmlTest, MidLineConsecutiveSpaces) {
  EXPECT_EQ(convert("One space"), kHeader + "One space" + kFooter);
  EXPECT_EQ(convert("Two  spaces"), kHeader + "Two&#160; spaces" + kFooter);
  EXPECT_EQ(convert("Three   spaces"), kHeader + "Three&#160;&#160; spaces" + kFooter);
  EXPECT_EQ(convert("Four    spaces"), kHeader + "Four&#160;&#160;&#160; spaces" + kFooter);
}

const std::string kMdHeader =
    "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
    "<!-- MD_CACHE_VERSION: 3 -->\n"
    "<!DOCTYPE html>\n<html>\n<head><title>test</title></head>\n<body>\n";

// Returns only the converted body of a Markdown document.
std::string md(std::string_view content) {
  StringPrint out;
  EXPECT_TRUE(TxtToHtml::stream("test.md", content, out));
  EXPECT_EQ(out.str.substr(0, kMdHeader.size()), kMdHeader);
  EXPECT_EQ(out.str.substr(out.str.size() - kFooter.size()), kFooter);
  return out.str.substr(kMdHeader.size(), out.str.size() - kMdHeader.size() - kFooter.size());
}

TEST(MarkdownTest, JoinsWrappedLinesIntoParagraphs) {
  EXPECT_EQ(md("one\ntwo\n\nthree"), "<p>one two</p>\n<p>three</p>\n");
  EXPECT_EQ(md("one  \ntwo\r\n"), "<p>one<br />two</p>\n");
  EXPECT_EQ(md(""), "");
}

TEST(MarkdownTest, Headings) {
  EXPECT_EQ(md("# Title\ntext"), "<h1>Title</h1>\n<p>text</p>\n");
  EXPECT_EQ(md("### Deep *one* ###"), "<h3>Deep <i>one</i></h3>\n");
  EXPECT_EQ(md("###### Six"), "<h6>Six</h6>\n");
  EXPECT_EQ(md("####### Seven"), "<p>####### Seven</p>\n");
  EXPECT_EQ(md("#hashtag"), "<p>#hashtag</p>\n");
  EXPECT_EQ(md("# C#"), "<h1>C#</h1>\n");
}

TEST(MarkdownTest, InlineStyles) {
  EXPECT_EQ(md("**bold** *italic* __bold__ _italic_ ~~gone~~"),
            "<p><b>bold</b> <i>italic</i> <b>bold</b> <i>italic</i> <del>gone</del></p>\n");
  EXPECT_EQ(md("***both*** and *a **nested** b*"), "<p><b><i>both</i></b> and <i>a <b>nested</b> b</i></p>\n");
  EXPECT_EQ(md("`a < *b*` and ``x ` y``"), "<p><code>a &lt; *b*</code> and <code>x ` y</code></p>\n");
  EXPECT_EQ(md("2 * 3 * 4, snake_case_name, \\*not\\*, a*b"), "<p>2 * 3 * 4, snake_case_name, *not*, a*b</p>\n");
  EXPECT_EQ(md("**open & <tag>"), "<p>**open &amp; &lt;tag&gt;</p>\n");
}

TEST(MarkdownTest, LinksAndImagesKeepTheirText) {
  EXPECT_EQ(md("See [the **docs**](https://x.org/a_(b)) now"), "<p>See the <b>docs</b> now</p>\n");
  EXPECT_EQ(md("![a cat](cat.png) [](https://x.org) [ ] task"), "<p>a cat https://x.org [ ] task</p>\n");
  EXPECT_EQ(md("[[Note]] and [[Other note|alias]]"), "<p>Note and alias</p>\n");
}

TEST(MarkdownTest, Lists) {
  EXPECT_EQ(
      md("- one\n- two\n  wrapped\n\n1. first\n2) second"),
      "<ul><li>one</li><li>two wrapped</li></ul>\n<ol><li value=\"1\">first</li><li value=\"2\">second</li></ol>\n");
  EXPECT_EQ(md("* a\n  - nested\n+ c"), "<ul><li>a</li><li>nested</li><li>c</li></ul>\n");
  EXPECT_EQ(md("-not a list\n1.5 either"), "<p>-not a list 1.5 either</p>\n");
}

TEST(MarkdownTest, OrderedListsKeepCounting) {
  // Blank lines and nested bullets close the <ol>; the numbers must still continue.
  EXPECT_EQ(md("1. a\n\n2. b\n   - sub\n3. c"),
            "<ol><li value=\"1\">a</li></ol>\n<ol><li value=\"2\">b</li></ol>\n<ul><li>sub</li></ul>\n"
            "<ol><li value=\"3\">c</li></ol>\n");
  EXPECT_EQ(md("1. a\n1. b\n1. c"), "<ol><li value=\"1\">a</li><li value=\"2\">b</li><li value=\"3\">c</li></ol>\n");
  EXPECT_EQ(md("5. five\n6. six\n\ntext\n\n1. new"),
            "<ol><li value=\"5\">five</li><li value=\"6\">six</li></ol>\n<p>text</p>\n"
            "<ol><li value=\"1\">new</li></ol>\n");
  EXPECT_EQ(md("1. a\n\n- top\n\n1. b"),
            "<ol><li value=\"1\">a</li></ol>\n<ul><li>top</li></ul>\n<ol><li value=\"1\">b</li></ol>\n");
  EXPECT_EQ(md("0. zero\n1. one"), "<ol><li value=\"1\">zero</li><li value=\"2\">one</li></ol>\n");
}

TEST(MarkdownTest, QuotesRulesAndCode) {
  EXPECT_EQ(md("> one\n> two\n>\n> three\n\nafter"),
            "<blockquote style=\"margin-left: 1em\">one two<br />three</blockquote>\n<p>after</p>\n");
  EXPECT_EQ(md("a\n\n---\n* * *\n___"), "<p>a</p>\n<hr />\n<hr />\n<hr />\n");
  EXPECT_EQ(md("```cpp\nif (a < b)\n  *x* = 1;\n```\nend"),
            "<pre>if (a &lt; b)<br />&#160;&#160;*x* = 1;</pre>\n<p>end</p>\n");
  EXPECT_EQ(md("~~~\nopen"), "<pre>open</pre>\n");
}

TEST(MarkdownTest, Tables) {
  EXPECT_EQ(md("| A | B |\n|---|:-:|\n| 1 | **2** |\n| a \\| b |\ntext"),
            "<table><tr><th>A</th><th>B</th></tr><tr><td>1</td><td><b>2</b></td></tr>"
            "<tr><td>a | b</td></tr></table>\n<p>text</p>\n");
}

TEST(MarkdownTest, SkipsFrontMatter) {
  EXPECT_EQ(md("---\ntitle: x\ntags: [a]\n---\n# T"), "<h1>T</h1>\n");
  EXPECT_EQ(md("text\n---\nmore"), "<p>text</p>\n<hr />\n<p>more</p>\n");
}

TEST(MarkdownTest, RepairsEncoding) {
  EXPECT_EQ(md("caf\xE9 **\xE2\x82\xAC**"), "<p>caf\xEF\xBF\xBD <b>\xE2\x82\xAC</b></p>\n");
}

TEST(MarkdownTest, LongLinesKeepAllTheirText) {
  // One paragraph per line is common; it is far longer than the 4 KB line buffer.
  std::string paragraph;
  for (int i = 0; i < 3000; i++) paragraph += "word ";
  paragraph += "**end**";
  std::string expected = "<p>";
  for (int i = 0; i < 3000; i++) expected += "word ";
  expected += "<b>end</b></p>\n";
  EXPECT_EQ(md(paragraph), expected);

  const std::string unbroken(10000, 'x');
  EXPECT_EQ(md(unbroken + "\nnext"), "<p>" + unbroken + " next</p>\n");
}

TEST(TxtToHtmlTest, PreservesCacheVersionTagsForBothFormats) {
  StringPrint out;
  ASSERT_TRUE(TxtToHtml::stream("test.MD", "text", out));
  EXPECT_EQ(out.str, kMdHeader + "<p>text</p>\n" + kFooter);
  EXPECT_NE(out.str.find(TxtToHtml::cacheVersionTag("test.MD")), std::string::npos);
  EXPECT_NE(convert("text").find(TxtToHtml::cacheVersionTag("test.txt")), std::string::npos);
}

TEST(TxtToHtmlTest, RepairsEncodingForExpat) {
  // Windows-1252, a stray continuation byte, a cut-off sequence, an overlong
  // form, a surrogate and U+FFFF each become one U+FFFD; valid text is kept.
  const std::string fffd = "\xEF\xBF\xBD";
  EXPECT_EQ(convert("caf\xE9 \x80 \xE2\x82 x \xC0\xAF \xED\xA0\x80 \xEF\xBF\xBF \xE2\x82\xAC"),
            kHeader + "caf" + fffd + " " + fffd + " " + fffd + " x " + fffd + fffd + " " + fffd + " " + fffd +
                " \xE2\x82\xAC" + kFooter);
  EXPECT_EQ(convert("end \xE2\x82"), kHeader + "end " + fffd + kFooter);
}

TEST(TxtToHtmlTest, KeepsSequencesSplitAcrossReads) {
  // The streamer reads 8 KB at a time; put a euro sign across the boundary.
  std::string content(8191, 'a');
  content += "\xE2\x82\xAC";
  const std::string html = convert(content);
  EXPECT_NE(html.find("a\xE2\x82\xAC" + kFooter), std::string::npos);
  EXPECT_EQ(html.find("\xEF\xBF\xBD"), std::string::npos);
}

}  // namespace
