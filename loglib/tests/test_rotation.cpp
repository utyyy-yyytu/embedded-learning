#include "log.h"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <glob.h>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <vector>

namespace {

int failures = 0;

#define CHECK(condition)                                                     \
    do {                                                                     \
        if (!(condition)) {                                                  \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__,     \
                         #condition);                                        \
            ++failures;                                                      \
        }                                                                    \
    } while (false)

std::string tempDir(const char* tag)
{
    char path[200];
    std::snprintf(path, sizeof(path), "/tmp/loglib_step5_%s_%ld",
                  tag, static_cast<long>(::getpid()));
    return std::string(path);
}

std::vector<std::string> globPaths(const std::string& pattern)
{
    glob_t found;
    std::memset(&found, 0, sizeof(found));

    std::vector<std::string> paths;
    if (::glob(pattern.c_str(), 0, nullptr, &found) == 0) {
        for (std::size_t i = 0; i < found.gl_pathc; ++i) {
            paths.push_back(found.gl_pathv[i]);
        }
    }
    ::globfree(&found);
    std::sort(paths.begin(), paths.end());
    return paths;
}

void removeContents(const std::string& dir)
{
    const std::vector<std::string> paths = globPaths(dir + "/*");
    for (std::size_t i = 0; i < paths.size(); ++i) {
        ::remove(paths[i].c_str());
    }
}

bool prepareDir(const std::string& dir)
{
    removeContents(dir);
    return ::mkdir(dir.c_str(), 0755) == 0 || errno == EEXIST;
}

void cleanupDir(const std::string& dir)
{
    removeContents(dir);
    ::rmdir(dir.c_str());
}

std::string readFile(const std::string& path)
{
    std::ifstream input(path.c_str(), std::ios::in | std::ios::binary);
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

bool fileExists(const std::string& path)
{
    struct stat st;
    return ::stat(path.c_str(), &st) == 0;
}

int parseSequence(const std::string& line)
{
    const std::size_t pos = line.find("ROT ");
    if (pos == std::string::npos) {
        return -1;
    }

    int seq = -1;
    if (std::sscanf(line.c_str() + pos, "ROT %d", &seq) != 1) {
        return -1;
    }
    return seq;
}

void testContinuity()
{
    const std::string dir = tempDir("continuity");
    if (!prepareDir(dir)) {
        std::fprintf(stderr, "test_rotation: cannot prepare %s\n", dir.c_str());
        ++failures;
        return;
    }

    const std::string base = dir + "/app.log";
    const int kRecords = 5000;
    const std::size_t kMaxBackups = 32;

    Logger::init(base.c_str(), LogLevel::INFO, OverflowPolicy::Block,
                 64 * 1024, 1024 * 1024, kMaxBackups);

    const std::string padding(900, 'x');
    for (int i = 0; i < kRecords; ++i) {
        LOG_INFO("ROT %05d %s", i, padding.c_str());
    }
    Logger::instance().flush();

    CHECK(Logger::droppedCount() == 0);

    const std::vector<std::string> archives = globPaths(base + ".*");
    CHECK(archives.size() >= 2);
    CHECK(archives.size() <= kMaxBackups);
    CHECK(fileExists(base));

    std::vector<std::string> all = archives;
    all.push_back(base);

    int expected = 0;
    std::size_t total = 0;
    std::size_t bad = 0;

    for (std::size_t f = 0; f < all.size(); ++f) {
        const std::string content = readFile(all[f]);
        if (!content.empty() && content[content.size() - 1] != '\n') {
            ++bad;
        }

        std::istringstream input(content);
        std::string line;
        while (std::getline(input, line)) {
            ++total;
            const int seq = parseSequence(line);
            if (seq < 0 || seq != expected) {
                ++bad;
            }
            expected = (seq < 0) ? expected : seq + 1;
        }
    }

    CHECK(total == static_cast<std::size_t>(kRecords));
    CHECK(expected == kRecords);
    CHECK(bad == 0);

    cleanupDir(dir);
}

void testCleanup()
{
    const std::string dir = tempDir("cleanup");
    if (!prepareDir(dir)) {
        std::fprintf(stderr, "test_rotation: cannot prepare %s\n", dir.c_str());
        ++failures;
        return;
    }

    const std::string base = dir + "/app.log";
    const int kRecords = 1000;
    const std::size_t kMaxBackups = 2;

    Logger::init(base.c_str(), LogLevel::INFO, OverflowPolicy::Block,
                 64 * 1024, 64 * 1024, kMaxBackups);

    const std::string padding(512, 'x');
    for (int i = 0; i < kRecords; ++i) {
        LOG_INFO("ROT %05d %s", i, padding.c_str());
    }
    Logger::instance().flush();

    CHECK(Logger::droppedCount() == 0);

    const std::vector<std::string> archives = globPaths(base + ".*");
    CHECK(archives.size() == kMaxBackups);
    CHECK(fileExists(base));

    int firstSeq = -1;
    if (!archives.empty()) {
        std::istringstream input(readFile(archives[0]));
        std::string line;
        if (std::getline(input, line)) {
            firstSeq = parseSequence(line);
        }
    }
    CHECK(firstSeq > 0);

    cleanupDir(dir);
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s continuity|cleanup\n", argv[0]);
        return 2;
    }

    const std::string name = argv[1];
    if (name == "continuity") {
        testContinuity();
    } else if (name == "cleanup") {
        testCleanup();
    } else {
        std::fprintf(stderr, "unknown test: %s\n", name.c_str());
        return 2;
    }

    if (failures != 0) {
        std::fprintf(stderr, "test_rotation %s: %d failure(s)\n",
                     name.c_str(), failures);
        return 1;
    }

    std::printf("test_rotation: %s OK\n", name.c_str());
    return 0;
}