import io

p = 'tests/net-req/req_test.req'
s = io.open(p, encoding='utf-8').read()

old = '''native {
// A .req may carry C++ the generated header needs -- the app's own classes,
// for a result that maps into one. Nothing here needs any; the block is
// present so that the lexer's raw-block handling and the #line after it are
// exercised too.
}'''
new = '''native {
// A .req carries the C++ the generated header needs: the app's own classes,
// for a result that maps into one. app::Person, app::Address, app::Tag,
// app::Contact and app::contacts() are all in here.
#include "req_test_types.h"
}'''
assert old in s
s = s.replace(old, new, 1)

s = s.rstrip('\n') + '''

//-----------------------------------------------------------------------------
// The json results
//-----------------------------------------------------------------------------

// Untyped: the document as it came. Nesting and types survive, and reading it
// cannot fail.
Raw {
    id: raw
    use request Common
    url "json/anything"
    result json object
}

// Typed, into classes the app already has: a struct written through its
// fields, a class with nothing but setters, and one of each in Person.
GetPerson {
    id: getperson
    use request Common
    url "json/person"

    result json object {
        type native "app::Person"

        member int    "age"      path "/person/age"        // set_age(), and required
        member string "name"     path "/person/name"       // a plain field
        member real   "score"    path "/person/score"
        member bool   "active"   path "/person/active"
        member string "nickname" path "/person/nickname": null   // left as it was
        member int    "rank"     path "/person/rank": 9          // the default, when absent

        // A nested object, into a class that has only setters. The members'
        // paths are relative to it, and default to their own names.
        member object<app::Address> "home" path "/person/home" {
            type native "app::Address"
            member string "city"
            member string "zip": "none"
        }

        // A list of objects; each member's path is relative to its element.
        member list<app::Tag> "tags" path "/person/tags" {
            type native "app::Tag"
            member string "name"
            member int    "weight": 0
        }

        member list<string> "words" path "/person/words"
    }
}

// The same mapping, reused whole through `use`, against answers that are
// wrong in one way each.
Loose     { id: loose     use request GetPerson url "json/loose" }     // quoted numbers, 1 for true
LooseNull { id: loosenull use request GetPerson url "json/null" }      // null is absent
NoMember  { id: nomember  use request GetPerson url "json/nomember" }  // no "age"
BadMember { id: badmember use request GetPerson url "json/wrong" }     // "age" is an object
BadJson   { id: badjson   use request GetPerson url "json/bad" }       // not json at all
NotObject { id: notobject use request GetPerson url "json/notobject" } // the document is a list

// A mapped result and `discard body`: the payload only, not a second copy.
QuietPerson {
    id: quietperson
    use request GetPerson
    url "json/person"
    discard body
}

// A struct dilc writes, holding another one.
GetHello {
    id: hello
    use request Common
    url "json/anything"

    result json object {
        type "Hello"
        member string "hello"
        member int    "n"
        member object "deep" path "/deep" {
            type "Deep"
            member list<string> "list"    // [1, 2, 3] read as strings
        }
    }
}

// An array, into a std::vector<T>.
ListPeople {
    id: people
    use request Common
    url "json/people"

    result json array path "/people" {
        type native "app::Contact"
        member string "id"
        member string "name"
        member int    "age": 0
    }
}

// ...and straight into a model, replacing every row.
FillContacts {
    id: fill
    use request Common
    url "json/people"

    result json array path "/people" into model "app::contacts()" {
        type native "app::Contact"
        member string "id"
        member string "name"
        member int    "age": 0
    }
}

// ...or merged by a key, so a row that is still there keeps its place.
MergeContacts {
    id: merge
    use request Common
    url "json/people2"

    result json array path "/people" into model "app::contacts()" key "id" {
        type native "app::Contact"
        member string "id"
        member string "name"
        member int    "age": 0
    }
}

// The array is not where the path says.
NoArray { id: noarray use request ListPeople url "json/nopeople" }

// One row of it will not map, which fails the answer rather than half of it.
BadRow  { id: badrow  use request ListPeople url "json/badrow" }
'''

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('req_test.req extended')
