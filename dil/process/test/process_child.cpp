// The program dil::process's tests start. One mode:
//
//   echo           copies stdin to stdout until EOF, then exits 0
//   lines N        writes N numbered lines to stdout ("line 0".."line N-1")
//   both           "out" to stdout, "err" to stderr, three times, alternating
//   exit N         exits with N at once
//   sleep MS       never reads stdin; sleeps MS milliseconds, then exits 3
//   env NAME       prints NAME's value (or <unset>)
//   cwd            prints the working directory
//   args ...       prints each argument in [brackets], one per line
//   orphan MS      starts itself as `sleep MS` with the same stdout and stderr,
//                  prints "parent done" and exits 0 at once: the grandchild
//                  keeps the output pipes open for MS milliseconds
//   chatter MS     writes 64 KB to stdout every 2 ms for MS milliseconds, then exits 4
//   orphan-chatter MS  as orphan, but the grandchild is `chatter MS`: the pipe
//                  is written to all the while (review 2026-11-20b)
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#if defined(_WIN32)
#include <direct.h>
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#define getcwd _getcwd
#else
#include <unistd.h>
#endif

int main(int argc, char** argv)
{
#if defined(_WIN32)
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
#endif
    if (argc < 2)
        return 100;
    const std::string mode = argv[1];
    if (mode == "echo")
    {
        // read(), not fread(): what has arrived, without waiting for a full buffer.
        char buf[4096];
        for (;;)
        {
#if defined(_WIN32)
            const int n = _read(0, buf, sizeof buf);
#else
            const ssize_t n = read(0, buf, sizeof buf);
#endif
            if (n <= 0)
                break;
            std::fwrite(buf, 1, (size_t)n, stdout);
            std::fflush(stdout);
        }
        return 0;
    }
    if (mode == "lines" && argc > 2)
    {
        const long n = std::atol(argv[2]);
        for (long i = 0; i < n; ++i)
            std::printf("line %ld\n", i);
        return 0;
    }
    if (mode == "both")
    {
        for (int i = 0; i < 3; ++i)
        {
            std::fputs("out\n", stdout);
            std::fflush(stdout);
            std::fputs("err\n", stderr);
            std::fflush(stderr);
        }
        return 0;
    }
    if (mode == "exit" && argc > 2)
        return std::atoi(argv[2]);
    if (mode == "sleep" && argc > 2)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(std::atol(argv[2])));
        return 3;
    }
    // Says something, waits, then leaves a file: whether a program walked away
    // from (or detached) went on running is whether the file is there.
    if (mode == "late-file" && argc > 3)
    {
        std::fputs("started\n", stdout);
        std::fflush(stdout);
        std::this_thread::sleep_for(std::chrono::milliseconds(std::atol(argv[2])));
        if (FILE* f = std::fopen(argv[3], "wb"))
        {
            std::fputs("done", f);
            std::fclose(f);
        }
        return 0;
    }
    if (mode == "env" && argc > 2)
    {
        const char* v = std::getenv(argv[2]);
        std::printf("%s", v ? v : "<unset>");
        return 0;
    }
    if (mode == "cwd")
    {
        char buf[4096];
        std::printf("%s", getcwd(buf, sizeof buf) ? buf : "?");
        return 0;
    }
    if (mode == "args")
    {
        for (int i = 2; i < argc; ++i)
            std::printf("[%s]\n", argv[i]);
        return 0;
    }
    if (mode == "chatter" && argc > 2)
    {
        const std::string chunk(65536, 'c');
        const auto        until = std::chrono::steady_clock::now() + std::chrono::milliseconds(std::atol(argv[2]));
        while (std::chrono::steady_clock::now() < until)
        {
            if (std::fwrite(chunk.data(), 1, chunk.size(), stdout) != chunk.size())
                return 5;   // the reader has gone
            std::fflush(stdout);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return 4;
    }
    if ((mode == "orphan" || mode == "orphan-chatter") && argc > 2)
    {
        const char* grand = mode == "orphan" ? "sleep" : "chatter";
#if defined(_WIN32)
        wchar_t self[MAX_PATH];
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        std::wstring cmd = L"\"" + std::wstring(self) + L"\" ";
        for (const char* c = grand; *c; ++c)
            cmd += (wchar_t)*c;
        cmd += L" ";
        for (const char* c = argv[2]; *c; ++c)
            cmd += (wchar_t)*c;
        STARTUPINFOW si = { sizeof si };
        si.dwFlags      = STARTF_USESTDHANDLES;
        si.hStdInput    = GetStdHandle(STD_INPUT_HANDLE);
        si.hStdOutput   = GetStdHandle(STD_OUTPUT_HANDLE);
        si.hStdError    = GetStdHandle(STD_ERROR_HANDLE);
        PROCESS_INFORMATION pi = {};
        if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi))
            return 102;
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
#else
        if (fork() == 0)
        {
            execl(argv[0], argv[0], grand, argv[2], (char*)nullptr);
            _exit(127);
        }
#endif
        std::printf("parent done\n");
        std::fflush(stdout);
        return 0;
    }
    return 101;
}
