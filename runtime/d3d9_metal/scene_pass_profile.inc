// Sample complete encoders without splitting tile passes or waiting for the GPU.
#ifndef FO2_IOS
struct PassSamples {
    static constexpr NSUInteger limit=128;
    id<MTLCounterSampleBuffer> buffer=nil;
    std::vector<std::string> labels;
    bool truncated=false;

    void report(uint64_t frame,uint64_t submission) const {
        const auto count=4*labels.size();
        NSData* data=[buffer resolveCounterRange:NSMakeRange(0,count)];
        if (data.length!=count*sizeof(MTLCounterResultTimestamp)) {
            fprintf(stderr,"[FO2 PASS] resolve failed frame=%llu\n",frame);
            return;
        }
        auto t=static_cast<const MTLCounterResultTimestamp*>(data.bytes);
        for (const auto& label:labels) {
            auto a=t[0].timestamp,b=t[1].timestamp,c=t[2].timestamp,d=t[3].timestamp;
            t+=4;
            if (a==MTLCounterErrorValue || b==MTLCounterErrorValue ||
                c==MTLCounterErrorValue || d==MTLCounterErrorValue || b<a || d<c) {
                fprintf(stderr,"[FO2 PASS] invalid counters frame=%llu name=%s\n",frame,label.c_str());
                continue;
            }
            fprintf(stderr,"[FO2 PASS TIME] frame=%llu submission=%llu vertex=%llu fragment=%llu name=%s\n",
                    frame,submission,(uint64_t)(b-a),(uint64_t)(d-c),label.c_str());
        }
    }
};
std::shared_ptr<PassSamples> passSamples;
bool profilePasses=profileFrames && std::getenv("FO2_PASS_PROFILE");
MTLCounterSampleBufferDescriptor* passDescriptor=nil;

void attachSamples(MTLRenderPassDescriptor* p,const char* label) {
    if (!passDescriptor && [device supportsCounterSampling:MTLCounterSamplingPointAtStageBoundary]) {
        for (id<MTLCounterSet> set in device.counterSets) {
            if (![set.name isEqualToString:MTLCommonCounterSetTimestamp]) continue;
            passDescriptor=[MTLCounterSampleBufferDescriptor new];
            passDescriptor.counterSet=set;
            passDescriptor.storageMode=MTLStorageModeShared;
            passDescriptor.sampleCount=4*PassSamples::limit;
            break;
        }
    }
    if (!passSamples) {
        NSError* error=nil;
        auto buffer=passDescriptor ? [device newCounterSampleBufferWithDescriptor:passDescriptor error:&error] : nil;
        if (!buffer) {
            NSLog(@"[FO2 PASS] profiling disabled: %@",error ?: @"stage timestamps unavailable");
            profilePasses=false;
            return;
        }
        passSamples=std::make_shared<PassSamples>();
        passSamples->buffer=buffer;
    }
    auto index=passSamples->labels.size();
    if (index>=PassSamples::limit) {
        if (!passSamples->truncated) {
            fprintf(stderr,"[FO2 PASS] truncated frame=%llu\n",uint64_t(frames+1));
            passSamples->truncated=true;
        }
        return;
    }
    // Distinguish the physical HDR attachment sets without splitting encoders.
    if (!std::strcmp(label,"hdr")) {
        label=p.colorAttachments[2].texture ? "hdr-masks" :
              p.colorAttachments[1].texture ? "hdr-material" : "hdr-color";
    }
    passSamples->labels.emplace_back(label);
    auto attachment=p.sampleBufferAttachments[0];
    attachment.sampleBuffer=passSamples->buffer;
    attachment.startOfVertexSampleIndex=index*4;
    attachment.endOfVertexSampleIndex=index*4+1;
    attachment.startOfFragmentSampleIndex=index*4+2;
    attachment.endOfFragmentSampleIndex=index*4+3;
}
#endif
id<MTLRenderCommandEncoder> renderEncoder(MTLRenderPassDescriptor* p,const char* label) {
#ifndef FO2_IOS
    if (profilePasses && (frames+1)%10==0) attachSamples(p,label);
#endif
    return [command renderCommandEncoderWithDescriptor:p];
}
