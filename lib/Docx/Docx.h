#pragma once

#include <Print.h>

#include <memory>
#include <string>
#include <string_view>

class BookMetadataCache;

// Lets the EPUB reader open a Word .docx file as a book with one chapter.
class Docx {
 public:
  // The chapter's href. Image paths in the converted HTML are relative to its folder.
  static constexpr const char* DOCUMENT_PATH = "word/document.xml";

  static bool isDocx(std::string_view path);
  // `cachedSize` is the document part's size when the cache was built.
  static bool validateCache(const std::string& filepath, const std::string& cachePath, size_t cachedSize);
  static bool streamToHtml(const std::string& filepath, Print& out);
  // Falls back to the file name when the document has no title.
  static void readMetadata(const std::string& filepath, std::string& title, std::string& author);
  static bool buildCache(const std::string& filepath, const std::string& cachePath,
                         std::unique_ptr<BookMetadataCache>& bookMetadataCache);
};
