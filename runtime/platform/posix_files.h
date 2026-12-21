#pragma once
// The subset of filesystem used by the player on pre-iOS 13 libc++.
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <iterator>
#include <memory>
#include <string>
#include <system_error>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace fo2fs {
class path {
    std::string text;
public:
    path()=default;
    path(const char* s):text(s) {}
    path(std::string s):text(std::move(s)) {}
    const char* c_str() const { return text.c_str(); }
    const std::string& string() const { return text; }
    const std::string& generic_string() const { return text; }
    operator std::string() const { return text; }
    bool empty() const { return text.empty(); }
    bool is_absolute() const { return !empty() && text.front()=='/'; }
    bool has_relative_path() const { return text.find_first_not_of('/')!=text.npos; }
    friend bool operator<(const path& a,const path& b) { return a.text<b.text; }
    friend bool operator==(const path& a,const path& b) { return a.text==b.text; }
    friend bool operator!=(const path& a,const path& b) { return !(a==b); }
    friend path operator/(const path& a,const path& b) {
        if (b.is_absolute() || a.empty()) return b;
        return a.text+(a.text.back()=='/' ? "" : "/")+b.text;
    }
    path& operator/=(const path& b) { return *this=*this/b; }
    path filename() const { return text.substr(text.rfind('/')+1); }
    path parent_path() const {
        auto i=text.rfind('/');
        return i==text.npos ? path{} : path(text.substr(0,i ? i : 1));
    }
    path extension() const {
        auto name=filename().text;
        auto i=name.rfind('.');
        return i==name.npos || !i || name==".." ? path{} : path(name.substr(i));
    }
    class iterator;
    iterator begin() const;
    iterator end() const;
    path lexically_normal() const;
    path lexically_relative(const path& base) const;
};
class path::iterator {
    const std::string* source;
    size_t index;
public:
    using value_type=path;
    using reference=path;
    using pointer=void;
    using difference_type=ptrdiff_t;
    using iterator_category=std::input_iterator_tag;
    iterator(const std::string& s,size_t i):source(&s),index(i) {}
    path operator*() const { return source->substr(index,source->find('/',index)-index); }
    iterator& operator++() {
        index=source->find_first_not_of('/',source->find('/',index));
        return *this;
    }
    bool operator==(const iterator& b) const { return source==b.source && index==b.index; }
    bool operator!=(const iterator& b) const { return !(*this==b); }
};
inline path::iterator path::begin() const { return {text,text.find_first_not_of('/')}; }
inline path::iterator path::end() const { return {text,text.npos}; }
inline path path::lexically_normal() const {
    path result=is_absolute() ? "/" : "";
    for (auto part:*this) {
        if (part==".") continue;
        if (part=="..") {
            if (result=="/") continue;
            if (!result.empty() && result.filename()!="..") {
                result=result.parent_path();
                continue;
            }
        }
        result/=part;
    }
    return result.empty() && !empty() ? path(".") : result;
}
inline path path::lexically_relative(const path& base) const {
    if (is_absolute()!=base.is_absolute()) return {};
    auto a=begin(), b=base.begin();
    while (a!=end() && b!=base.end() && *a==*b) { ++a; ++b; }
    path result;
    for (;b!=base.end();++b) if (*b!=".") result/="..";
    for (;a!=end();++a) result/=*a;
    return result.empty() ? path(".") : result;
}

inline std::error_code failure() { return {errno,std::generic_category()}; }
inline void check(std::error_code ec,const path& p) {
    if (ec) throw std::system_error(ec,p.string());
}
inline path canonical(const path& p) {
    std::unique_ptr<char,decltype(&std::free)> name(::realpath(p.c_str(),nullptr),std::free);
    if (!name) throw std::system_error(failure(),p.string());
    return name.get();
}
inline path weakly_canonical(const path& p) {
    // Resolve the longest existing prefix. Reject dangling symlinks and
    // permission failures rather than treating them as new guest files.
    auto prefix=p;
    path suffix;
    while (!prefix.empty()) {
        struct stat st{};
        if (!::lstat(prefix.c_str(),&st)) break;
        if (errno!=ENOENT && errno!=ENOTDIR) throw std::system_error(failure(),p.string());
        if (prefix=="/") throw std::system_error(failure(),p.string());
        suffix=suffix.empty() ? prefix.filename() : prefix.filename()/suffix;
        prefix=prefix.parent_path();
    }
    if (prefix.empty()) return p.lexically_normal();
    auto root=canonical(prefix);
    return suffix.empty() ? root : (root/suffix).lexically_normal();
}

inline mode_t status(const path& p,std::error_code& ec,bool link=false) {
    struct stat st{};
    ec.clear();
    if ((link ? ::lstat(p.c_str(),&st) : ::stat(p.c_str(),&st))<0) {
        if (errno!=ENOENT && errno!=ENOTDIR) ec=failure();
        return 0;
    }
    return st.st_mode;
}
inline mode_t symlink_status(const path& p,std::error_code& ec) { return status(p,ec,true); }
inline mode_t symlink_status(const path& p) {
    std::error_code ec;
    auto mode=symlink_status(p,ec);
    check(ec,p);
    return mode;
}
inline bool is_directory(mode_t m) { return S_ISDIR(m); }
inline bool is_regular_file(mode_t m) { return S_ISREG(m); }
inline bool is_symlink(mode_t m) { return S_ISLNK(m); }
inline bool is_directory(const path& p,std::error_code& ec) { return is_directory(status(p,ec)); }
inline bool exists(const path& p,std::error_code& ec) { return status(p,ec)!=0; }
inline bool exists(const path& p) { std::error_code ec; bool ok=exists(p,ec); check(ec,p); return ok; }
inline bool is_directory(const path& p) { std::error_code ec; bool ok=is_directory(p,ec); check(ec,p); return ok; }
inline uint64_t file_size(const path& p,std::error_code& ec) {
    struct stat st{};
    ec.clear();
    if (::stat(p.c_str(),&st)) { ec=failure(); return UINT64_MAX; }
    return st.st_size;
}
inline uint64_t file_size(const path& p) { std::error_code ec; auto n=file_size(p,ec); check(ec,p); return n; }

struct entry {
    fo2fs::path name;
    const fo2fs::path& path() const { return name; }
};
inline std::vector<entry> directory_iterator(const path& p,std::error_code& ec) {
    std::vector<entry> entries;
    std::unique_ptr<DIR,decltype(&closedir)> dir(opendir(p.c_str()),closedir);
    if (!dir) { ec=failure(); return entries; }
    ec.clear();
    for (;;) {
        errno=0;
        auto item=readdir(dir.get());
        if (!item) { if (errno) ec=failure(); break; }
        std::string name=item->d_name;
        if (name!="." && name!="..") entries.push_back({p/name});
    }
    return entries;
}
inline std::vector<entry> directory_iterator(const path& p) {
    std::error_code ec;
    auto entries=directory_iterator(p,ec);
    check(ec,p);
    return entries;
}
inline void create_directories(const path& p,std::error_code& ec) {
    ec.clear();
    path current=p.is_absolute() ? "/" : "";
    for (auto part:p) {
        current/=part;
        if (!::mkdir(current.c_str(),0755)) continue;
        if (errno==EEXIST && is_directory(current,ec)) continue;
        if (!ec) ec=failure();
        return;
    }
}
inline void create_directories(const path& p) { std::error_code ec; create_directories(p,ec); check(ec,p); }
inline void create_directory(const path& p) {
    if (::mkdir(p.c_str(),0755) && (errno!=EEXIST || !is_directory(p))) throw std::system_error(failure(),p.string());
}
inline void rename(const path& a,const path& b,std::error_code& ec) {
    ec.clear();
    if (::rename(a.c_str(),b.c_str())) ec=failure();
}
inline void rename(const path& a,const path& b) { std::error_code ec; rename(a,b,ec); check(ec,a); }
inline void remove(const path& p,std::error_code& ec) {
    ec.clear();
    if (::remove(p.c_str()) && errno!=ENOENT) ec=failure();
}
inline void remove(const path& p) { std::error_code ec; remove(p,ec); check(ec,p); }
inline void remove_all(const path& p) {
    if (is_directory(symlink_status(p)))
        for (auto& f:directory_iterator(p)) remove_all(f.path());
    remove(p);
}
enum class copy_options { none=0, overwrite_existing=1, recursive=2, skip_existing=4, skip_symlinks=8 };
inline copy_options operator|(copy_options a,copy_options b) { return copy_options(int(a)|int(b)); }
inline bool has(copy_options flags,copy_options bit) { return (int(flags)&int(bit))!=0; }
inline bool copy_file(const path& from,const path& to,copy_options opts,std::error_code& ec) {
    ec.clear();
    int in=::open(from.c_str(),O_RDONLY|O_NOFOLLOW);
    if (in<0) { ec=failure(); return false; }
    int out=::open(to.c_str(),O_WRONLY|O_CREAT|O_NOFOLLOW|(has(opts,copy_options::overwrite_existing)?0:O_EXCL),0644);
    if (out<0) {
        if (errno!=EEXIST || !has(opts,copy_options::skip_existing)) ec=failure();
        ::close(in);
        return false;
    }
    struct stat src{},dst{};
    if (fstat(in,&src) || fstat(out,&dst)) ec=failure();
    else if (!S_ISREG(src.st_mode) || !S_ISREG(dst.st_mode) ||
             (src.st_dev==dst.st_dev && src.st_ino==dst.st_ino)) ec=std::make_error_code(std::errc::invalid_argument);
    else if (ftruncate(out,0)) ec=failure();
    char buf[16384];
    while (!ec) {
        auto n=::read(in,buf,sizeof buf);
        if (!n) break;
        if (n<0) { if (errno!=EINTR) ec=failure(); continue; }
        for (ssize_t i=0;i<n;) {
            auto m=::write(out,buf+i,n-i);
            if (m<0 && errno==EINTR) continue;
            if (m<=0) { ec=failure(); break; }
            i+=m;
        }
    }
    if (::close(out) && !ec) ec=failure();
    ::close(in);
    return !ec;
}
inline void copy(const path& from,const path& to,copy_options opts) {
    auto mode=symlink_status(from);
    if (is_symlink(mode) && has(opts,copy_options::skip_symlinks)) return;
    if (is_directory(mode) && has(opts,copy_options::recursive)) {
        if (is_symlink(symlink_status(to))) throw std::runtime_error("Destination is a symlink");
        create_directory(to);
        for (auto& item:directory_iterator(from)) copy(item.path(),to/item.path().filename(),opts);
    } else {
        std::error_code ec;
        copy_file(from,to,opts,ec);
        check(ec,to);
    }
}
}
