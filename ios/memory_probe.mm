#ifdef FO2_COMPACT_GUEST_MEMORY
#include "../runtime/guest/guest_heap.h"
#endif
#import <UIKit/UIKit.h>
#include <mach/mach.h>
#include <sys/mman.h>
#include <os/proc.h>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <unistd.h>

@interface FO2MemoryProbe : UIResponder <UIApplicationDelegate>
@property(nonatomic,strong) UIWindow* window;
- (void)launchInWindow:(UIWindow*)window;
@end
@implementation FO2MemoryProbe
- (BOOL)application:(UIApplication*)application didFinishLaunchingWithOptions:(NSDictionary*)options {
    if (@available(iOS 13.0,*)) {
        // The scene delegate provides the window.
    } else {
        [self launchInWindow:[[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds]];
    }
    return YES;
}
- (void)launchInWindow:(UIWindow*)window {
    self.window=window;
    UIViewController* controller=[UIViewController new];self.window.rootViewController=controller;
    controller.view.backgroundColor=UIColor.blackColor;
    UILabel* label=[[UILabel alloc] initWithFrame:CGRectInset(controller.view.bounds,24,24)];
    label.textColor=UIColor.whiteColor;label.numberOfLines=0;
    label.autoresizingMask=UIViewAutoresizingFlexibleWidth|UIViewAutoresizingFlexibleHeight;
    [controller.view addSubview:label];[self.window makeKeyAndVisible];
    dispatch_async(dispatch_get_main_queue(),^{
        NSMutableArray* attempts=[NSMutableArray array];
        const uint64_t length=1ull<<32;
        // No VM_FLAGS_OVERWRITE: occupied mappings are never replaced.
        for(uint64_t candidate:{0x200000000ull,0x240000000ull,0x280000000ull,0x2c0000000ull,0x2d0000000ull,0x400000000ull,0x7000000000ull,0x7100000000ull,0ull}){
            vm_address_t address=candidate;
            kern_return_t status=vm_map(mach_task_self(),&address,length,0,candidate?VM_FLAGS_FIXED:VM_FLAGS_ANYWHERE,
                MEMORY_OBJECT_NULL,0,FALSE,VM_PROT_NONE,VM_PROT_READ|VM_PROT_WRITE,VM_INHERIT_NONE);
            bool passed=false;
            if(status==KERN_SUCCESS){
                passed=!candidate||address==candidate;
                const size_t page=getpagesize();
                for(uint64_t offset:{0x400000ull,0x80000000ull,0xffff0000ull}){
                    uint8_t* value=reinterpret_cast<uint8_t*>(address+offset);
                    if(mprotect(value,page,PROT_READ|PROT_WRITE)){passed=false;break;}
                    uint32_t expected=uint32_t(offset)^0x12345678u,actual=0;
                    std::memcpy(value,&expected,4);std::memcpy(&actual,value,4);
                    passed=passed&&actual==expected;
                }
                vm_address_t occupied=address;
                auto second=vm_map(mach_task_self(),&occupied,length,0,VM_FLAGS_FIXED,
                    MEMORY_OBJECT_NULL,0,FALSE,VM_PROT_NONE,VM_PROT_READ|VM_PROT_WRITE,VM_INHERIT_NONE);
                passed=passed&&second!=KERN_SUCCESS;
                if(second==KERN_SUCCESS)vm_deallocate(mach_task_self(),occupied,length);
                vm_deallocate(mach_task_self(),address,length);
            }
            [attempts addObject:@{@"base":[NSString stringWithFormat:@"0x%llx",(unsigned long long)address],
                @"anywhere":@(candidate==0),
                @"bytes":@(length),@"mach_status":@(status),@"error":[NSString stringWithUTF8String:mach_error_string(status)],@"passed":@(passed)}];
        }
        NSNumber* available=nil;
        if (@available(iOS 13.0,*)) available=@(os_proc_available_memory());
        NSMutableDictionary* report=[@{@"physical":@(TARGET_OS_SIMULATOR==0),@"attempts":attempts,
            @"os":UIDevice.currentDevice.systemVersion,@"available_memory":available ?: NSNull.null,
            @"extended_addressing_requested":@NO} mutableCopy];
#ifdef FO2_COMPACT_GUEST_MEMORY
        try {
            testGuestMemory();
            GuestMemory memory;
            testGuestHeaps(memory);
            report[@"compact_runtime"]=@{@"bytes":@(GuestMemory::size),@"passed":@YES};
        } catch(const std::exception& e) {
            report[@"compact_runtime"]=@{@"passed":@NO,@"error":[NSString stringWithUTF8String:e.what()]};
        }
#endif
        NSData* json=[NSJSONSerialization dataWithJSONObject:report options:NSJSONWritingPrettyPrinted error:nil];
        NSString* documents=NSSearchPathForDirectoriesInDomains(NSDocumentDirectory,NSUserDomainMask,YES).firstObject;
        [json writeToFile:[documents stringByAppendingPathComponent:@"memory-probe.json"] atomically:YES];
        label.text=[[NSString alloc] initWithData:json encoding:NSUTF8StringEncoding];
    });
}
@end
API_AVAILABLE(ios(13.0))
@interface FO2SceneDelegate : UIResponder <UIWindowSceneDelegate>
@end
@implementation FO2SceneDelegate
- (void)scene:(UIScene*)scene willConnectToSession:(UISceneSession*)session options:(UISceneConnectionOptions*)options {
    [(FO2MemoryProbe*)UIApplication.sharedApplication.delegate launchInWindow:[[UIWindow alloc] initWithWindowScene:(UIWindowScene*)scene]];
}
@end
int main(int argc,char** argv){@autoreleasepool{return UIApplicationMain(argc,argv,nil,NSStringFromClass(FO2MemoryProbe.class));}}
