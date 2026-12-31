#include <stdlib.h>

#ifdef _WIN32
#define UNUSED(name) \
  void name(void) { abort(); } \
  void *__imp_##name = name;
#else
#define UNUSED(name) \
  void name(void) { abort(); }
#endif

UNUSED(xmlAddChild)
UNUSED(xmlCopyNamespace)
UNUSED(xmlDocDumpFormatMemoryEnc)
UNUSED(xmlDocGetRootElement)
UNUSED(xmlDocSetRootElement)
UNUSED(xmlFree)
UNUSED(xmlFreeDoc)
UNUSED(xmlFreeNode)
UNUSED(xmlFreeNs)
UNUSED(xmlNewDoc)
UNUSED(xmlNewNs)
UNUSED(xmlNewProp)
UNUSED(xmlReadMemory)
UNUSED(xmlSetGenericErrorFunc)
UNUSED(xmlStrdup)
UNUSED(xmlUnlinkNode)
