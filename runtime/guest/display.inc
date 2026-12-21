// Startup queries are synchronous CPU operations. No adapter handle, queue
// or live device is required. Never cast a guest stack slot to a host record.
template<class Record,class Fill>
static uint32_t writeDisplayRecord(uint32_t address,Fill fill) {
    Record value{};
    const auto status=fill(address ? &value : nullptr);
    if (status>=0 && address) {
        if (!memory->writable(address,sizeof value)) throw GuestStop("Invalid display output "+hex(address));
        std::memcpy(ptr(address,sizeof value),&value,sizeof value);
    }
    return uint32_t(status);
}
extern "C" uint32_t fo2_display_count() {
    return fo2render::displayProfile().displayCount();
}
extern "C" uint32_t fo2_display_mode_count() {
    return fo2render::displayProfile().modeCount();
}
extern "C" uint32_t fo2_display_mode(uint32_t index,uint32_t format,uint32_t address) {
    return writeDisplayRecord<fo2guest::display::Mode>(address,[&](auto* out) {
        return fo2guest::display::mode(fo2render::displayProfile(),index,format,out);
    });
}
extern "C" uint32_t fo2_display_current(uint32_t address) {
    return fo2_display_mode(0,fo2guest::keys::format::X8R8G8B8,address);
}
extern "C" uint32_t fo2_display_identity(uint32_t address) {
    return writeDisplayRecord<fo2guest::display::Identity>(address,[](auto* out) {
        return fo2guest::display::identity(fo2render::displayProfile(),out);
    });
}
extern "C" uint32_t fo2_display_caps(uint32_t index,uint32_t type,uint32_t address) {
    return writeDisplayRecord<fo2guest::display::Capabilities>(address,[&](auto* out) {
        return fo2guest::display::caps(fo2render::displayProfile(),index,type,out);
    });
}
extern "C" uint32_t fo2_display_format(uint32_t tag,uint32_t kind,uint32_t usage) {
    return fo2guest::display::format(fo2render::displayProfile(),tag,kind,usage);
}
extern "C" uint32_t fo2_display_samples(uint32_t type) {
    return fo2guest::display::samples(fo2render::displayProfile(),type,nullptr);
}
extern "C" uint32_t fo2_display_presentation() {
    return fo2render::displayProfile().supportsPresentation() ? 0 : uint32_t(fo2guest::keys::status::NOTAVAILABLE);
}
