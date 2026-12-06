# expat is its own target: on a case-insensitive file system its <memory.h>
# would otherwise resolve to lib/Memory/Memory.h.
add_library(docx_test_expat STATIC
  ${REPO_ROOT}/lib/expat/xmlparse.c
  ${REPO_ROOT}/lib/expat/xmlrole.c
  ${REPO_ROOT}/lib/expat/xmltok.c
)
target_include_directories(docx_test_expat PUBLIC ${REPO_ROOT}/lib/expat)
target_compile_definitions(docx_test_expat PUBLIC
  XML_CONTEXT_BYTES=0
  XML_GE=0
  XML_STATIC
)

add_executable(DocxToHtmlTest
  DocxToHtmlTest.cpp
  ${REPO_ROOT}/lib/Docx/DocxToHtml.cpp
)

target_include_directories(DocxToHtmlTest PRIVATE
  ${REPO_ROOT}/lib/Docx
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/test/chapter_html_slim_parser/stubs
)

target_link_libraries(DocxToHtmlTest PRIVATE
  crosspoint_test_common
  docx_test_expat
  GTest::gtest_main
)

gtest_discover_tests(DocxToHtmlTest)
