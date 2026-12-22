// What a shared dil_support compiles (dil/cmake/dil_shared_support.cmake): nothing.
// Its objects are in the dil_support.lib it links, built once for every project
// with the same flags.
namespace dil {
namespace shared_support_stub {
int unused = 0;
} // namespace shared_support_stub
} // namespace dil
