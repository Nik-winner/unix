#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

#include <openssl/evp.h>

namespace fs = std::filesystem;

struct FileInfo {
    fs::path path;
    dev_t    dev;
    ino_t    ino;
    off_t    size;
};

struct Key {
    dev_t       dev;
    off_t       size;
    std::string hash;
    bool operator<(const Key& o) const {
        if (dev  != o.dev)  return dev  < o.dev;
        if (size != o.size) return size < o.size;
        return hash < o.hash;
    }
};

static bool sha1_file(const fs::path& p, std::string& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) return false;
    if (EVP_DigestInit_ex(ctx, EVP_sha1(), nullptr) != 1) {
        EVP_MD_CTX_free(ctx); return false;
    }
    char buf[65536];
    bool ok = true;
    while (f.read(buf, sizeof buf) || f.gcount() > 0) {
        if (EVP_DigestUpdate(ctx, buf, static_cast<size_t>(f.gcount())) != 1) {
            ok = false; break;
        }
    }
    if (f.bad()) ok = false;
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    if (ok && EVP_DigestFinal_ex(ctx, md, &len) != 1) ok = false;
    EVP_MD_CTX_free(ctx);
    if (!ok) return false;
    static const char hex[] = "0123456789abcdef";
    out.clear();
    out.reserve(len * 2);
    for (unsigned i = 0; i < len; ++i) {
        out.push_back(hex[md[i] >> 4]);
        out.push_back(hex[md[i] & 0xF]);
    }
    return true;
}

static bool same_content(const fs::path& a, const fs::path& b) {
    std::ifstream fa(a, std::ios::binary), fb(b, std::ios::binary);
    if (!fa || !fb) return false;
    char ba[65536], bb[65536];
    for (;;) {
        fa.read(ba, sizeof ba);
        fb.read(bb, sizeof bb);
        std::streamsize na = fa.gcount(), nb = fb.gcount();
        if (na != nb || std::memcmp(ba, bb, static_cast<size_t>(na)) != 0)
            return false;
        if (na == 0) return true;
    }
}

static bool replace_with_hardlink(const fs::path& canon, const fs::path& victim) {
    const fs::path dir = victim.parent_path();
    const std::string base =
        ".dedup-tmp-" + std::to_string(static_cast<long>(getpid())) + "-";
    for (int i = 0; i < 1000; ++i) {
        const fs::path tmp = dir / (base + std::to_string(i));
        if (::link(canon.c_str(), tmp.c_str()) != 0) {
            if (errno == EEXIST) continue;
            std::cerr << "  link: " << std::strerror(errno) << "\n";
            return false;
        }
        if (std::rename(tmp.c_str(), victim.c_str()) != 0) {
            std::cerr << "  rename: " << std::strerror(errno) << "\n";
            ::unlink(tmp.c_str());
            return false;
        }
        return true;
    }
    std::cerr << "  не удалось подобрать временное имя\n";
    return false;
}

static void usage(const char* prog) {
    std::cout << "Использование: " << prog << " [опции] КАТАЛОГ\n"
              << "  -n, --dry-run  показать действия без изменений\n"
              << "  -c, --verify   побайтово сравнить файлы перед связыванием\n"
              << "  -v, --verbose  печатать хэш каждого файла\n"
              << "  -h, --help     эта справка\n";
}

int main(int argc, char** argv) {
    bool dry = false, verify = false, verbose = false;
    std::string root;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if      (a == "-n" || a == "--dry-run") dry = true;
        else if (a == "-c" || a == "--verify")  verify = true;
        else if (a == "-v" || a == "--verbose") verbose = true;
        else if (a == "-h" || a == "--help")    { usage(argv[0]); return 0; }
        else if (!a.empty() && a[0] == '-') {
            std::cerr << "Неизвестная опция: " << a << "\n"; usage(argv[0]); return 1;
        }
        else if (root.empty()) root = a;
        else { std::cerr << "Лишний аргумент: " << a << "\n"; return 1; }
    }
    if (root.empty()) { usage(argv[0]); return 1; }

    std::error_code ec;
    if (!fs::is_directory(root, ec) || ec) {
        std::cerr << "Не каталог: " << root << "\n"; return 1;
    }

    std::map<Key, std::vector<FileInfo>> groups;
    size_t total = 0, skipped = 0;
    auto it = fs::recursive_directory_iterator(
        root, fs::directory_options::skip_permission_denied, ec);
    if (ec) { std::cerr << "Обход: " << ec.message() << "\n"; return 1; }
    for (const auto end = fs::recursive_directory_iterator(); it != end; it.increment(ec)) {
        if (ec) { std::cerr << "Пропуск: " << ec.message() << "\n"; ec.clear(); ++skipped; continue; }
        const fs::directory_entry& e = *it;
        std::error_code ec2;
        const fs::file_status st = e.symlink_status(ec2);
        if (ec2 || !fs::is_regular_file(st)) { ++skipped; continue; }
        struct stat sb{};
        if (::stat(e.path().c_str(), &sb) != 0) { ++skipped; continue; }
        std::string h;
        if (!sha1_file(e.path(), h)) {
            std::cerr << "Не читается: " << e.path().string() << "\n"; ++skipped; continue;
        }
        ++total;
        if (verbose) std::cout << h << "  " << e.path().string() << "\n";
        groups[Key{sb.st_dev, sb.st_size, h}]
            .push_back(FileInfo{e.path(), sb.st_dev, sb.st_ino, sb.st_size});
    }

    size_t linked = 0, dup_groups = 0;
    unsigned long long saved = 0;
    for (const auto& [key, files] : groups) {
        if (files.size() < 2) continue;
        const FileInfo& canon = files.front();
        bool has_dup = false;
        for (const auto& f : files)
            if (f.ino != canon.ino) { has_dup = true; break; }
        if (!has_dup) continue;
        ++dup_groups;
        std::cout << "\nГруппа SHA1=" << key.hash << " (" << key.size << " байт):\n"
                  << "  оставить: " << canon.path.string() << "\n";
        for (const auto& f : files) {
            if (f.ino == canon.ino) continue;
            if (verify && !same_content(canon.path, f.path)) {
                std::cerr << "  КОЛЛИЗИЯ ХЭША, пропуск: " << f.path.string() << "\n";
                continue;
            }
            std::cout << "  ссылка:   " << f.path.string()
                      << " -> " << canon.path.string() << "\n";
            if (dry) { ++linked; saved += static_cast<unsigned long long>(f.size); continue; }
            if (replace_with_hardlink(canon.path, f.path)) {
                ++linked; saved += static_cast<unsigned long long>(f.size);
            }
        }
    }

    std::cout << "\nпросканировано " << total
              << ", пропущено " << skipped
              << ", групп-дубликатов " << dup_groups
              << ", заменено ссылками " << linked
              << "\n";
    return 0;
}
