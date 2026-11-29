#import <AppKit/AppKit.h>
#include <cstdio>
#include <cstring>
int main(int argc,char** argv){
  if(argc==2&&!std::strcmp(argv[1],"--check")){
    std::puts("standard\nssr\nrt");return 0;
  }
  @autoreleasepool{
    [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    NSAlert* alert=[NSAlert new];alert.messageText=@"FlatOut 2 — режим отражений";
    alert.informativeText=@"Стандартный: оригинальные отражения. SSR: без RT. RT: экспериментальный, без SSR; пока поддерживает не все материалы и использует экранный цвет для части объектов.";
    [alert addButtonWithTitle:@"Запустить"];[alert addButtonWithTitle:@"Отмена"];
    NSPopUpButton* modes=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(0,0,370,30) pullsDown:NO];
    [modes addItemsWithTitles:@[@"Стандартный",@"SSR — без RT",@"RT — экспериментальный, без SSR"]];
    alert.accessoryView=modes;[NSApp activateIgnoringOtherApps:YES];
    if([alert runModal]!=NSAlertFirstButtonReturn){std::puts("cancel");return 0;}
    const char* values[]={"standard","ssr","rt"};NSInteger selected=modes.indexOfSelectedItem;
    if(selected<0||selected>2)return 2;std::puts(values[selected]);return 0;
  }
}
