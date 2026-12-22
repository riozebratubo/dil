# 11. Files: ZIP archives and XML

**Modules:** `dil/zip` (read and write `.zip` files) and `dil/xml` (read XML).
**Switch them on:** nothing to switch on; each costs nothing until used.

Two everyday file formats. A `.zip` is many files packed into one — backups,
e-books (an EPUB is a zip), downloaded bundles. XML is a text format of tags,
`<book title="Dune"/>`, still found in feeds, office files and e-books.

## Reading a zip

```cpp checked
#include "dil/zip/dil_zip.h"

void list_zip(const std::string& path)
{
    dil::zip::Archive zip;
    if (!zip.open(path.c_str()))
    {
        printf("cannot open: %s\n", zip.error().c_str());
        return;
    }

    for (const dil::zip::Entry& e : zip.entries())          // every file inside
        printf("%s, %llu bytes\n", e.name.c_str(), (unsigned long long)e.size);

    std::vector<uint8_t> readme;
    if (zip.read("README.txt", readme))                     // one file, unpacked
        printf("README is %zu bytes\n", readme.size());
}
```

Opening a zip reads only its table of contents. A file inside is unpacked only
when you `read()` it, so a big archive opens instantly.

## Writing a zip

A backup of the app's database and a text file:

```cpp checked
#include "dil/zip/dil_zip_writer.h"

bool make_backup(const std::string& zip_path, const std::string& db_path)
{
    dil::zip::Writer zip;
    if (!zip.open(zip_path.c_str()))
        return false;                                  // zip.error() says why

    zip.add_file("notes.db", db_path.c_str());         // a file from disk
    std::string about = "Backup made by My App";
    zip.add("about.txt", std::vector<uint8_t>(about.begin(), about.end()));
    return zip.close();                                // false if anything failed
}
```

Always check what `close()` returns: it is the moment the archive is finished.

To let the person save or send the backup, see `FileDialog` in
[The platform](05-the-platform.md#picking-a-file), or
`dil::platform::share_file()`.

## Reading XML

`dil::xml::Reader` walks a document **one piece at a time**: a start tag, some
text, an end tag. You look at each piece and keep what you want:

```cpp checked
#include "dil/xml/dil_xml.h"

// <library><book title="Dune" year="1965"/><book title="Emma" year="1815"/></library>
void list_books(const std::string& text)
{
    dil::xml::Reader xml(text);
    while (!xml.at_end())
    {
        if (xml.read_next() != dil::xml::Token::StartElement)
            continue;                                   // skip text, end tags, comments
        if (xml.name() == "book")
            printf("%s (%s)\n", std::string(xml.attribute("title")).c_str(),
                                std::string(xml.attribute("year")).c_str());
    }
    if (xml.has_error())
        printf("broken XML at line %llu: %s\n", (unsigned long long)xml.error().line,
               xml.error().message.c_str());
}
```

This is the shape of a stream reader.

Two things to remember:

- The reader **borrows** the text you give it: keep that string alive while
  you read (never pass a temporary).
- `name()`, `attribute()` and `text()` hand you **views** into the text — copy
  them into a `std::string` (as above) if you keep them past the next
  `read_next()`.
- A broken document stops at the error, and everything before it was read
  correctly.

## Both together: an EPUB's table of contents

An EPUB is a zip with an XML file, `META-INF/container.xml`, saying where the
book's contents are:

```cpp checked
#include "dil/zip/dil_zip.h"
#include "dil/xml/dil_xml.h"

std::string epub_root(const std::string& path)
{
    dil::zip::Archive zip;
    std::vector<uint8_t> bytes;
    if (!zip.open(path.c_str()) || !zip.read("META-INF/container.xml", bytes))
        return std::string();

    const std::string text(bytes.begin(), bytes.end());   // the reader borrows it: keep it alive
    dil::xml::Reader xml(text);
    while (!xml.at_end())
        if (xml.read_next() == dil::xml::Token::StartElement && xml.name() == "rootfile")
            return std::string(xml.attribute("full-path"));
    return std::string();
}
```

## Safety

Both treat files as untrusted: a damaged or hostile zip cannot make the app
read past the file or allocate gigabytes, and a hostile XML cannot nest
forever. You still check the return values.

## Going further

- [ZIP and XML reference](../../dil/README.md#dilzip)
- [12. Documents](12-documents.md) — showing an HTML chapter or a book

## Next

[12. Documents](12-documents.md)
