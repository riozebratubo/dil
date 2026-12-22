//-----------------------------------------------------------------------------
// The bodies
//-----------------------------------------------------------------------------
//
// Every one of these goes to /echo, which sends back exactly what it was
// given, so what the block built is readable twice over: in the answer, and in
// what fake::seen() recorded.

// A directory of this test's own, under the platform's temp, made once.
std::string work_dir()
{
    static std::string dir;
    if (!dir.empty())
        return dir;

    const char* tmp = getenv("TEMP");
    if (!tmp || !*tmp)
        tmp = getenv("TMPDIR");
    if (!tmp || !*tmp)
        tmp = ".";

    dir = std::string(tmp) + "/dil-req-unit-test";
#if defined(_WIN32)
    _mkdir(dir.c_str());
#else
    mkdir(dir.c_str(), 0775);
#endif
    return dir;
}

std::string write_file(const char* name, const std::string& bytes)
{
    const std::string path = work_dir() + "/" + name;
    if (FILE* f = fopen(path.c_str(), "wb"))
    {
        if (!bytes.empty())
            fwrite(bytes.data(), 1, bytes.size(), f);
        fclose(f);
    }
    return path;
}

long long file_size(const std::string& path)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
        return -1;
    fseek(f, 0, SEEK_END);
    const long long n = ftell(f);
    fclose(f);
    return n;
}

bool contains(const std::string& haystack, const char* needle)
{
    return haystack.find(needle) != std::string::npos;
}

void test_bodies()
{
    section("bodies");

    //-- body json --------------------------------------------------------

    {
        req::PostJson r;
        r.set_name("Ann");

        bool done = false;
        req::PostJson::Result got;
        r.send([&](const req::PostJson::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the json body went out");
        check(got.success, "...and came back");

        // The fields are walked in the descriptor's order, which is sorted by
        // name -- so the document reads age, name, ok, size, tag.
        check_eq(got.text,
                 "{\"age\":7,\"name\":\"Ann\",\"ok\":true,\"size\":1.5,"
                 "\"tag\":[\"red\",\"green\"]}",
                 "`body json` writes the post params as one document");
        check_eq(seen_header("Content-Type"), "application/json", "...as application/json");
    }

    //-- body raw ---------------------------------------------------------

    {
        req::PostRaw r;
        r.set_Number("42");

        bool done = false;
        req::PostRaw::Result got;
        r.send([&](const req::PostRaw::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the raw body went out");
        check_eq(got.text, "hello 42", "`body raw` is the block's text, interpolated");
        check_eq(seen_header("Content-Type"), "text/plain; charset=utf-8",
                 "...with the type the block stated");
    }

    {
        req::PostRawPlain r;
        bool              done = false;
        req::PostRawPlain::Result got;
        r.send([&](const req::PostRawPlain::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the untyped raw body went out");
        check_eq(got.text, "plain", "...and is what the block wrote");
        check_eq(seen_header("Content-Type"), "text/plain; charset=utf-8",
                 "...with text/plain by default");
    }

    //-- body file --------------------------------------------------------

    {
        const std::string path = write_file("upload.txt", "the file's own bytes");

        req::PostFile r;
        r.set_Path(path);

        bool done = false;
        req::PostFile::Result got;
        r.send([&](const req::PostFile::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the file body went out");
        check_eq(got.text, "the file's own bytes", "`body file` sends the file as it is read");
        check_eq(seen_header("Content-Type"), "text/plain; charset=utf-8",
                 "...with the content type guessed from the extension");
    }

    {
        // A path that is not there fails before anything goes on the wire.
        const int before = seen_requests();

        req::PostFile r;
        r.set_Path(work_dir() + "/there-is-no-such-file.bin");

        bool done = false;
        req::PostFile::Result got;
        r.send([&](const req::PostFile::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "a missing body file still calls the handler");
        check(!got.success, "...and it failed");
        check(got.failure == rq::Failure::FileWrite, "...with Failure::FileWrite");
        check(contains(got.message, "not there"), "...saying the file is not there");
        check_eq(seen_requests(), before, "...having sent nothing");
    }

    //-- body multipart ---------------------------------------------------

    {
        const std::string photo = write_file("photo.png", "\x89PNG-not-really");

        req::PostMultipart r;
        r.set_photo(photo);

        bool done = false;
        req::PostMultipart::Result got;
        r.send([&](const req::PostMultipart::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the multipart body went out");
        check(got.success, "...and came back");

        const std::string ct = seen_header("Content-Type");
        check(ct.compare(0, 30, "multipart/form-data; boundary=") == 0,
              "...as multipart/form-data with a boundary");

        check(contains(got.text, "name=\"note\""), "a post param is a form part");
        check(contains(got.text, "from DIL"), "...carrying its value");
        check(contains(got.text, "name=\"photo\""), "a file field is a file part");
        check(contains(got.text, "filename=\"photo.png\""), "...named after the file");
        check(contains(got.text, "Content-Type: image/png"), "...with the type the .req stated");
        check(contains(got.text, "PNG-not-really"), "...and the file's own bytes");
    }

    {
        req::PostMultipart r;
        r.set_photo(work_dir() + "/no-photo-here.png");

        bool done = false;
        req::PostMultipart::Result got;
        r.send([&](const req::PostMultipart::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "a missing file part calls the handler");
        check(got.failure == rq::Failure::FileWrite, "...with Failure::FileWrite");
        check(contains(got.message, "photo"), "...naming the field");
    }

    //-- a verb that is not POST ------------------------------------------

    {
        req::PutRaw r;
        bool        done = false;
        req::PutRaw::Result got;
        r.send([&](const req::PutRaw::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "a PUT with a body went out");
        check_eq(got.text, "put me", "...and carried it");

        fake::Seen&                 sn = fake::seen();
        std::lock_guard<std::mutex> lock(sn.m);
        check(sn.method == Method::Put, "...as a PUT");
    }

    //-- build(), for a caller that wants the Request itself ---------------

    {
        req::PostJson  r;
        r.set_name("x");
        const Request  built = r.build();
        check_eq(built.headers.value("Content-Type"), "application/json",
                 "build() forms the body too");
        check(contains(built.body, "\"name\":\"x\""), "...with what was set in it");
    }
}

//-----------------------------------------------------------------------------
// The file results
//-----------------------------------------------------------------------------

void test_files()
{
    section("file results");

    const std::string dir = work_dir() + "/out";

    {
        req::GetFile r;
        r.set_Dir(dir);

        bool done = false;
        req::GetFile::Result got;
        r.send([&](const req::GetFile::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the file result came back");
        check(got.success, "...having worked");
        check_eq(got.filename, "answer-getfile.bin", "the name is the template, interpolated");
        check_eq(got.path, (dir + "/answer-getfile.bin").c_str(), "...under the directory it named");
        check_eq(file_size(got.path), 4096, "...and the bytes are on disk");
        check(got.body.empty(), "a file result never holds the body in memory");
        check_eq(got.received, 4096, "...but it says how much went past");
    }

    {
        // The directory is made if it is not there: two levels of it.
        const std::string deep = dir + "/a/b";
        req::GetFile      r;
        r.set_Dir(deep);

        bool done = false;
        req::GetFile::Result got;
        r.send([&](const req::GetFile::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "a file result under a directory that did not exist");
        check(got.success, "...made it");
        check_eq(file_size(deep + "/answer-getfile.bin"), 4096, "...and wrote the file there");
    }

    {
        // A value going into a *name* loses its path separators: a field names
        // a file, never a directory.
        req::NamedFile r;
        r.set_Dir(dir);
        r.set_Leaf("a/b:c");

        bool done = false;
        req::NamedFile::Result got;
        r.send([&](const req::NamedFile::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "a name made of a value came back");
        check_eq(got.filename, "a_b_c.bin", "...with its separators turned into underscores");
        check_eq(file_size(got.path), 64, "...and the file is where the name says");
    }

    {
        // {cache} with nothing called: the platform is asked once.
        check(!rq::dirs().cache.empty(), "the platform named a cache directory");

        req::CacheFile r;
        bool           done = false;
        req::CacheFile::Result got;
        r.send([&](const req::CacheFile::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "a {cache} file result came back");
        check(got.success, "...having worked");
        check(got.path.compare(0, rq::dirs().cache.size(), rq::dirs().cache) == 0,
              "...under the platform's own cache directory");
        check_eq(file_size(got.path), 1024, "...with the bytes in it");
        remove(got.path.c_str());
    }

    {
        // A directory that cannot be made, because a file is in the way.
        const std::string blocker = write_file("blocker", "not a directory");

        req::BadDir r;
        r.set_Dir(blocker + "/under-a-file");

        const int before = seen_requests();
        bool      done   = false;
        req::BadDir::Result got;
        r.send([&](const req::BadDir::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "a directory that cannot be made calls the handler");
        check(!got.success, "...and it failed");
        check(got.failure == rq::Failure::FileWrite, "...with Failure::FileWrite");
        check_eq(seen_requests(), before, "...before anything went on the wire");
    }

    {
        // A 404 writes nothing, and says what the server said rather than
        // blaming the disk.
        req::MissingFile r;
        r.set_Dir(dir);

        bool done = false;
        req::MissingFile::Result got;
        r.send([&](const req::MissingFile::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "a 404 to a file result came back");
        check(!got.success, "...and it failed");
        check(got.failure == rq::Failure::HttpStatus, "...as an http status, not a write");
        check_eq(got.status, 404, "...saying which");
        check(got.path.empty(), "...and nothing was written");
        check_eq(file_size(dir + "/never.bin"), -1, "...not even a part of a file");
    }

    {
        // Blocking, on this thread, with the same result.
        req::GetFile r;
        r.set_Dir(dir);
        r.set_Name("blocking.bin");

        const req::GetFile::Result got = r.send_blocking();
        check(got.success, "send_blocking() wrote the file");
        check_eq(got.filename, "blocking.bin", "...under the name it was given");
        check_eq(file_size(got.path), 4096, "...with the bytes in it");
    }
}

//-----------------------------------------------------------------------------
// Progress
//-----------------------------------------------------------------------------

// A stand-in for a DIL screen: it declares set_progress() and set_received()
// and no set_sent() or set_attempt(), which is what proves the adaptor writes
// only what a screen actually has.
struct FakeScreen
{
    float progress = -2.0f;
    float received = -1.0f;
    int   writes   = 0;

    void set_progress(float v)
    {
        progress = v;
        ++writes;
    }
    void set_received(float v) { received = v; }
};

void test_progress()
{
    section("progress");

    {
        req::GetBytes r;

        int   calls = 0;
        float last  = -2.0f;
        bool  done  = false;

        r.send(
            [&](const req::GetBytes::Result&) { done = true; },
            [&](const net::Progress& p) {
                ++calls;
                last = p.fraction();
            });
        check(pump_until(done), "a request with a progress handler came back");
        check(calls > 0, "...and the progress handler ran");
        check(last >= 0.0f && last <= 1.0f, "...with a fraction between 0 and 1");
    }

    {
        // ...and the same, onto a screen's properties, which is the one line a
        // .dil-backed app writes.
        FakeScreen screen;

        req::GetBytes r;
        bool          done = false;
        r.send([&](const req::GetBytes::Result&) { done = true; },
               rq::progress_into(&screen));
        check(pump_until(done), "progress_into() delivered");
        check(screen.writes > 0, "...writing the screen's progress property");
        check(screen.received > 0.0f, "...and the one for bytes received");
        check(screen.progress >= 0.0f && screen.progress <= 1.0f,
              "...with a fraction the screen can bind a bar to");
    }

    {
        // An upload's progress: the file body is the half that moves first.
        const std::string path = write_file("big-upload.bin", std::string(200000, 'u'));

        req::PostFile r;
        r.set_Path(path);

        long long most = 0;
        bool      done = false;
        r.send([&](const req::PostFile::Result&) { done = true; },
               [&](const net::Progress& p) {
                   if (p.sent > most)
                       most = p.sent;
               });
        check(pump_until(done), "the upload came back");
        check_eq(most, 200000, "...and progress saw every byte of it go");
    }
}
