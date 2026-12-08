// mpqx <archive> <outdir>: extracts every file of an .otr / MPQ archive (by its (listfile)). Built by convert.sh.
#include <StormLib.h>
#include <cstdio>
#include <string>
#include <filesystem>
#include <vector>
int main(int argc, char** argv) {
    HANDLE mpq;
    if (!SFileOpenArchive(argv[1], 0, MPQ_OPEN_READ_ONLY, &mpq)) { printf("open failed\n"); return 1; }
    SFILE_FIND_DATA fd;
    HANDLE f = SFileFindFirstFile(mpq, "*", &fd, nullptr);
    int n = 0;
    if (f) do {
        std::string name = fd.cFileName;
        HANDLE h;
        if (!SFileOpenFileEx(mpq, name.c_str(), 0, &h)) continue;
        DWORD size = SFileGetFileSize(h, nullptr);
        std::vector<char> buf(size);
        DWORD got = 0;
        SFileReadFile(h, buf.data(), size, &got, nullptr);
        SFileCloseFile(h);
        for (auto& c : name) if (c == '\\') c = '/';
        std::filesystem::path out = std::filesystem::path(argv[2]) / name;
        std::filesystem::create_directories(out.parent_path());
        FILE* o = fopen(out.c_str(), "wb"); fwrite(buf.data(), 1, got, o); fclose(o);
        n++;
    } while (SFileFindNextFile(f, &fd));
    printf("%d files\n", n);
}
