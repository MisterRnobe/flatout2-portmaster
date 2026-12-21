#define FO2_POSIX_FILES
#include "../runtime/platform/files.h"
#include "../runtime/content/inflate_exact.h"
#include <cassert>
#include <fstream>
#include <string>

int main(int argc,char** argv) {
    assert(argc==2);
    using namespace fo2fs;
    auto root=canonical(argv[1]);
    auto original=root/"old"/"Savegame", saves=root/"Savegame";
    create_directories(original/"profile");
    auto src=original/"profile"/"a.dat";
    std::ofstream(src)<<"data";
    assert(src.extension()==".dat" && file_size(src)==4);
    assert(path("a/b/../c").lexically_normal()=="a/c");
    assert(path("../outside").lexically_normal()=="../outside");
    assert(*src.lexically_relative(saves).begin()=="..");
    assert(weakly_canonical(original/"missing"/"a")==original/"missing"/"a");
    assert(!symlink(root.c_str(),(original/"outside").c_str()));
    assert(weakly_canonical(original/"outside"/"new")==root/"new");
    assert(!symlink((root/"absent").c_str(),(original/"broken").c_str()));
    bool rejected=false;
    try { weakly_canonical(original/"broken"/"new"); }
    catch (const std::system_error&) { rejected=true; }
    assert(rejected);
    const auto flags=copy_options::recursive|copy_options::skip_symlinks|copy_options::skip_existing;
    copy(original,saves,flags);
    auto dest=saves/"profile"/"a.dat";
    assert(!symlink_status(saves/"outside") && !symlink_status(saves/"broken"));
    assert(file_size(dest)==4);
    std::ofstream(dest)<<"new";
    copy(original,saves,flags);
    assert(file_size(dest)==3);
    std::error_code ec;
    assert(!copy_file(src,src,copy_options::overwrite_existing,ec) && ec && file_size(src)==4);
    assert(copy_file(src,dest,copy_options::overwrite_existing,ec) && !ec && file_size(dest)==4);
    rename(dest,saves/"other");
    assert(!exists(dest) && exists(saves/"other"));
    remove_all(original);
    assert(exists(saves/"other") && !exists(original));
    uint8_t input[]={1,2,3},packed[64]{},output[4]{};
    uLongf bytes=sizeof packed;
    assert(compress(packed,&bytes,input,sizeof input)==Z_OK);
    assert(fo2content::inflateExact(output,3,packed,bytes));
    assert(output[2]==3);
    assert(!fo2content::inflateExact(output,3,packed,bytes-1));
    assert(!fo2content::inflateExact(output,3,packed,bytes+1));
    assert(!fo2content::inflateExact(output,2,packed,bytes));
    assert(!fo2content::inflateExact(output,4,packed,bytes));
}
