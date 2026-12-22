// dil::sql's Java (dil/sql/android/dil/DilSql.java) when the build had no JDK
// to compile it with: no dex, so an app built `SQLITE system` opens nothing
// (Database::open() says why) instead of failing to link.
namespace dil {
namespace sql {

extern const unsigned char kSqlDex[] = { 0 };
extern const unsigned int  kSqlDexSize = 0;

} // namespace sql
} // namespace dil
