// Unpacks the data file of tools/android_data.py into the app's folder. Files are written by several threads: the storage of a phone answers slowly to each one.
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <fcntl.h>
#ifdef __ANDROID__
#include <jni.h>
#endif
#include <mutex>
#include <set>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>
#include <zlib.h>

static std::atomic<long long> ad_read{0}; static std::atomic<bool> ad_stop{false};
struct AdFile { std::string path; std::vector<uint8_t> d; };

// "" when it went well; otherwise what happened, for the player's report
std::string android_unpack(int fd, const std::string& dir) {
    ad_read = 0; ad_stop = false;
    char mg[6]; if (read(fd, mg, 6) != 6 || memcmp(mg, "TTTD1\n", 6)) return "formato";
    std::mutex mx; std::condition_variable cv; std::deque<AdFile> q; size_t held = 0; bool end = false; std::atomic<bool> bad{false}; std::atomic<int> err{0};
    std::vector<std::thread> th;
    for (int i = 0; i < 4; i++) th.emplace_back([&] {
        for (;;) {
            AdFile f; { std::unique_lock<std::mutex> l(mx); cv.wait(l, [&] { return !q.empty() || end; }); if (q.empty()) return; f = std::move(q.front()); q.pop_front(); }
            const int o = open(f.path.c_str(), O_CREAT | O_TRUNC | O_WRONLY, 0644); size_t w = 0;
            while (o >= 0 && w < f.d.size()) { const ssize_t k = write(o, f.d.data() + w, f.d.size() - w); if (k <= 0) break; w += (size_t)k; }
            if (o < 0 || w < f.d.size()) { err = errno; bad = true; }
            if (o >= 0) close(o);
            { std::lock_guard<std::mutex> l(mx); held -= f.d.size() + 256; } cv.notify_all();
        }
    });
    z_stream z{}; inflateInit2(&z, 31); std::vector<uint8_t> in(1 << 20), buf; size_t at = 0; buf.reserve(4 << 20);
    auto need = [&](size_t n) {
        while (buf.size() - at < n) {
            if (at > (1u << 20)) { buf.erase(buf.begin(), buf.begin() + (long)at); at = 0; }
            if (!z.avail_in) { const ssize_t k = read(fd, in.data(), in.size()); if (k <= 0) return false; ad_read += k; z.next_in = in.data(); z.avail_in = (uInt)k; }
            const size_t s = buf.size(); buf.resize(s + (1 << 20)); z.next_out = buf.data() + s; z.avail_out = 1 << 20;
            const int r = inflate(&z, Z_NO_FLUSH); buf.resize(s + (1 << 20) - z.avail_out);
            if (r != Z_OK && r != Z_STREAM_END) return false;
            if (r == Z_STREAM_END && buf.size() - at < n) return false;
        }
        return true;
    };
    struct stat st; const bool saved = !stat((dir + "/generated/src/save").c_str(), &st);   // the player's own save stays
    std::set<std::string> dirs; std::string why; uint32_t n = 0;
    auto mk = [&](const std::string& p) { for (size_t i = dir.size() + 1; (i = p.find('/', i)) != std::string::npos; i++) { std::string d = p.substr(0, i); if (dirs.insert(d).second) mkdir(d.c_str(), 0755); } };
    for (;;) {
        if (ad_stop) { why = "cancelado"; break; }
        if (bad) { why = err == ENOSPC ? "espacio" : std::string("escribir: ") + strerror(err); break; }
        if (!need(6)) { why = "incompleto"; break; }
        uint16_t ln; uint32_t sz; memcpy(&ln, &buf[at], 2); memcpy(&sz, &buf[at + 2], 4); at += 6;
        if (!ln) { if (sz != n) why = "incompleto"; break; }
        if (sz > (512u << 20) || !need((size_t)ln + sz)) { why = "incompleto"; break; }
        AdFile f; const std::string name((const char*)&buf[at], ln); at += ln;
        if (name[0] == '/' || name.find("..") != std::string::npos) { why = "formato"; break; }
        if (saved && !name.compare(0, 19, "generated/src/save/")) { at += sz; n++; continue; }
        f.path = dir + "/" + name; mk(f.path); if (name.back() == '/') { n++; continue; } f.d.assign(buf.begin() + (long)at, buf.begin() + (long)(at + sz)); at += sz; n++;
        { std::unique_lock<std::mutex> l(mx); cv.wait(l, [&] { return held < (48u << 20); }); held += f.d.size() + 256; q.push_back(std::move(f)); } cv.notify_all();
    }
    { std::lock_guard<std::mutex> l(mx); end = true; } cv.notify_all(); for (auto& t : th) t.join();
    inflateEnd(&z);
    if (why.empty() && bad) why = err == ENOSPC ? "espacio" : std::string("escribir: ") + strerror(err);
    return why;
}

#ifdef __ANDROID__
extern "C" JNIEXPORT jstring JNICALL Java_com_ijue30s_tttrecomp_Data_unpack(JNIEnv* e, jclass, jint fd, jstring dir) {
    const char* p = e->GetStringUTFChars(dir, nullptr); const std::string d = p; e->ReleaseStringUTFChars(dir, p);
    return e->NewStringUTF(android_unpack(fd, d).c_str());
}
extern "C" JNIEXPORT jlong JNICALL Java_com_ijue30s_tttrecomp_Data_done(JNIEnv*, jclass) { return ad_read; }
extern "C" JNIEXPORT void JNICALL Java_com_ijue30s_tttrecomp_Data_stop(JNIEnv*, jclass) { ad_stop = true; }
#endif
