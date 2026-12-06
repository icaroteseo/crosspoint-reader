#include "Docx.h"

#include <Epub/BookMetadataCache.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Txt.h>
#include <ZipFile.h>

#include <cstring>

#include "DocxToHtml.h"

namespace {

constexpr size_t ZIP_CHUNK_SIZE = 4096;

// Feeds one archive member through the parser. The lookup parts are optional in a .docx.
bool parsePart(const std::string& filepath, const char* member, DocxToHtml& parser) {
  const bool read = ZipFile(filepath).readFileToStream(member, parser, ZIP_CHUNK_SIZE);
  return parser.finish() && read;
}

void parseOptionalPart(const std::string& filepath, const char* member, DocxToHtml::Part part, DocxParts& parts) {
  size_t size = 0;
  if (!ZipFile(filepath).getInflatedFileSize(member, &size)) return;
  DocxToHtml parser(part, parts);
  if (!parsePart(filepath, member, parser)) {
    LOG_ERR("DOCX", "Could not read %s; continuing without it", member);
  }
}

void removeExtractedImages(const std::string& cachePath) {
  auto dir = Storage.open(cachePath.c_str());
  if (!dir || !dir.isDirectory()) return;
  char name[48];
  for (auto entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
    name[0] = '\0';
    entry.getName(name, sizeof(name));
    entry.close();
    if (strncmp(name, "img_", 4) == 0) Storage.remove((cachePath + "/" + name).c_str());
  }
}

}  // namespace

bool Docx::isDocx(std::string_view path) { return FsHelpers::hasDocxExtension(path); }

bool Docx::streamToHtml(const std::string& filepath, Print& out) {
  const uint32_t t0 = millis();
  DocxParts parts;
  parseOptionalPart(filepath, "word/_rels/document.xml.rels", DocxToHtml::Part::Relationships, parts);
  parseOptionalPart(filepath, "word/styles.xml", DocxToHtml::Part::Styles, parts);
  parts.resolveStyleInheritance();
  parseOptionalPart(filepath, "word/numbering.xml", DocxToHtml::Part::Numbering, parts);

  DocxToHtml converter(DocxToHtml::Part::Document, parts, &out, FsHelpers::getFileNameWithoutExtension(filepath));
  if (!parsePart(filepath, DOCUMENT_PATH, converter)) {
    LOG_ERR("DOCX", "Failed to convert %s", filepath.c_str());
    return false;
  }
  LOG_DBG("DOCX", "Converted %s to HTML in %lu ms", filepath.c_str(), millis() - t0);
  return true;
}

void Docx::readMetadata(const std::string& filepath, std::string& title, std::string& author) {
  DocxParts parts;
  parseOptionalPart(filepath, "docProps/core.xml", DocxToHtml::Part::CoreProperties, parts);
  title = parts.title.empty() ? FsHelpers::getFileNameWithoutExtension(filepath) : std::move(parts.title);
  author = std::move(parts.author);
}

bool Docx::validateCache(const std::string& filepath, const std::string& cachePath, size_t cachedSize) {
  const std::string htmlPath = cachePath + "/html/0.html";
  if (Storage.exists(htmlPath.c_str())) {
    HalFile htmlFile;
    char header[96] = {0};
    if (!Storage.openFileForRead("DOCX", htmlPath, htmlFile) || htmlFile.read(header, sizeof(header) - 1) <= 0 ||
        strstr(header, DocxToHtml::CACHE_VERSION_TAG) == nullptr) {
      LOG_DBG("DOCX", "HTML cache version mismatch: %s", htmlPath.c_str());
      return false;
    }
  }

  size_t size = 0;
  if (!ZipFile(filepath).getInflatedFileSize(DOCUMENT_PATH, &size) || size != cachedSize) {
    LOG_DBG("DOCX", "Document changed since it was cached: %s", filepath.c_str());
    return false;
  }
  return true;
}

bool Docx::buildCache(const std::string& filepath, const std::string& cachePath,
                      std::unique_ptr<BookMetadataCache>& bookMetadataCache) {
  // Pages are cleared by the shared builder. Images extracted from an older version of the
  // document must go too; reading progress and the cover stay.
  removeExtractedImages(cachePath);

  std::string title, author;
  readMetadata(filepath, title, author);
  return Txt::buildSingleChapterCache(filepath, cachePath, bookMetadataCache, DOCUMENT_PATH, title, author);
}
