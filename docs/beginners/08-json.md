# 8. JSON: dil::json

**Module:** `dil/json` — read, build and write JSON. **Switch it on:** nothing
to switch on.

JSON is the text format most web APIs speak:
`{"name": "Ada", "age": 36, "tags": ["math", "code"]}`. `dil::json` turns that
text into a value your C++ can read, and builds values to send.

## One type for everything: Value

A `dil::json::Value` can hold any piece of JSON: nothing (`null`), `true` or
`false`, a number, a string, an array `[ ]` or an object `{ }`. You read inside
it with `[ ]`, the way you would read a map:

```cpp checked
#include "dil/json/dil_json.h"

void read_person(const std::string& text)
{
    dil::json::Value parsed;
    dil::json::Error err;
    if (!dil::json::parse(text, parsed, &err))
    {
        printf("bad JSON: %s\n", err.summary().c_str());   // "1:17: expected ',' or '}'"
        return;
    }
    const dil::json::Value& person = parsed;                // read through a const

    std::string name = person["name"].to_string();          // "Ada"
    int age          = person["age"].to_int();              // 36
    std::string city = person["address"]["city"].to_string("unknown");

    for (const dil::json::Value& tag : person["tags"])
        printf("tag: %s\n", tag.to_string().c_str());

    printf("%s, %d, %s\n", name.c_str(), age, city.c_str());
}
```

## Reading never fails

This is the friendliest thing about `dil::json`: reading something that is not
there does not crash, and does not need checking first. It gives you the
default you ask for:

- `person["phone"].to_string()` is `""` if there is no `phone`.
- `person["address"]["city"].to_string("unknown")` is `"unknown"` if there is
  no `address`, or no `city` in it, or it is a number instead of text.
- `person["age"].to_int(-1)` is `-1` if `age` is missing or not a number.

To ask whether something is there: `person.has("phone")`, or
`person["phone"].is_null()`.

Hold a value you are only reading as `const dil::json::Value` (as above). The
non-`const` `[ ]` is the one that *builds*, and would add the missing names.

## Building JSON to send

```cpp checked
#include "dil/json/dil_json.h"

std::string make_order()
{
    dil::json::Value order = dil::json::object();
    order["item"]     = "coffee";
    order["quantity"] = 2;
    order["paid"]     = true;
    order["extras"].push_back("milk");                  // makes an array on the way
    order["extras"].push_back("sugar");
    order["customer"]["name"] = "Ada";                  // makes an object on the way

    return order.dump();      // {"item":"coffee","quantity":2,"paid":true,...}
}
```

`dump()` writes one line; `dump(2)` indents by two spaces, for people to read.

## JSON from the network

A `dil::net::Response` parses its own body:

```cpp checked
void landed(const dil::net::Response& r)
{
    dil::json::Error err;
    const dil::json::Value doc = r.json(&err);
    if (!err.ok())
    {
        screen.set_outcome(err.summary());
        return;
    }
    screen.set_title(doc["title"].to_string());
    screen.set_count((int)doc["items"].size());
}
```

## Into a list the screen shows

To show a JSON array in a `ListView`, copy each element into a struct the
screen declares, and hand the list to the screen. With

```dil
struct Book { title: string, year: int }

Shelf : Item {
    property list<Book> books: []
    ListView {
        id: list
        anchors.fill: parent
        model: books
        delegate: ItemDelegate { width: list.width; text: "{model.title} ({model.year})" }
    }
}
```

the C++ is a loop (`ui::Book` is the struct dilc wrote for `Book`):

```cpp
std::vector<ui::Book> rows;
for (const dil::json::Value& b : doc["books"])
{
    ui::Book row;
    row.title = b["title"].to_string();
    row.year  = b["year"].to_int();
    rows.push_back(row);
}
shelf.set_books(rows);
```

[Declared requests](09-declared-requests.md) can write this loop for you.

## Files people write: comments and trailing commas

Real JSON allows no comments and no comma after the last item. For a settings
file a person edits, relax both:

```cpp checked
bool load_config(const std::string& text, dil::json::Value& config)
{
    dil::json::Options relaxed;
    relaxed.comments        = true;
    relaxed.trailing_commas = true;
    return dil::json::parse(text, config, nullptr, relaxed);
}
```

## Going further

- [JSON reference](../../dil/README.md#json) — numbers, the streaming
  parser, what it costs
- `samples/fetch` — JSON from a real API into a list

## Next

[9. Declared requests](09-declared-requests.md)
