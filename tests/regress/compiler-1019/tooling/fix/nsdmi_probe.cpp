// Does clang -Wextra warn on an aggregate init that leaves out a field with a
// default member initializer? (Catalog gains plural_fn; old 4-field inits.)
struct C { const char* a; int b; int (*fn)(int) = nullptr; };
static int f(int n) { return n; }
const C x = { "x", 1 };
const C y = { "y", 2, &f };
int use() { return x.b + y.b; }
