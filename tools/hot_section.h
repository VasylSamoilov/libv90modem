/* V90M_HOT for tools/hot-check.sh, which passes this with -include: a section
 * whose name is no .text name, so that it stays one of its own in the linked
 * program and the marked functions can be told by their addresses. */
#define V90M_HOT __attribute__((section("v90m_hot")))
