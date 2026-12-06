#pragma once

#include <Print.h>

#include <memory>
#include <string>
#include <string_view>

class BookMetadataCache;

class Txt {
 public:
  static bool isTxtOrMd(std::string_view path);
  static bool validateCache(const std::string& filepath, const std::string& cachePath, size_t cachedSize);
  static void invalidateCache(const std::string& cachePath);
  static bool streamTxtToHtml(const std::string& filepath, Print& out);
  static std::string findCompanionCoverImage(const std::string& filepath);
  static bool convertCoverImageToBmp(const std::string& imagePath, const std::string& destBmpPath, int thumbHeight = 0,
                                     bool cropped = false, bool originalThresholds = false);
  static bool buildTxtCache(const std::string& filepath, const std::string& cachePath,
                            std::unique_ptr<BookMetadataCache>& bookMetadataCache);
  // Writes book.bin for a document shown as one chapter. `chapterHref` names the content that
  // Epub::readItemContentsToStream converts to HTML. The cover is an image next to the file.
  static bool buildSingleChapterCache(const std::string& filepath, const std::string& cachePath,
                                      std::unique_ptr<BookMetadataCache>& bookMetadataCache, const char* chapterHref,
                                      const std::string& title, const std::string& author);
};
