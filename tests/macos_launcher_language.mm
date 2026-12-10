// Exercise the real AppKit menu actions without showing a modal window or starting a game.
#define main gameLauncherMain
#include "../runtime/host/macos_app_launcher.mm"
#undef main
#import <objc/runtime.h>

static NSModalResponse response = NSAlertFirstButtonReturn;
static NSModalResponse exerciseForm(NSAlert* dialog, SEL) {
    NSGridView* grid = (NSGridView*)dialog.accessoryView;
    NSPopUpButton* language = (NSPopUpButton*)[grid cellAtColumnIndex:1 rowIndex:4].contentView;
    NSPopUpButton* display = (NSPopUpButton*)[grid cellAtColumnIndex:1 rowIndex:1].contentView;
    NSPopUpButton* fps = (NSPopUpButton*)[grid cellAtColumnIndex:1 rowIndex:2].contentView;
    NSPopUpButton* mode = (NSPopUpButton*)[grid cellAtColumnIndex:1 rowIndex:3].contentView;
    require([dialog.buttons[0].title isEqual:@"Play"], "Saved language was not applied");
    [display selectItemAtIndex:1];
    [fps selectItemAtIndex:5];
    [mode selectItemAtIndex:1];
    for (NSInteger i=0; i<language.numberOfItems; ++i) {
        [language selectItemAtIndex:i];
        require([language sendAction:language.action to:language.target], "Language action was not delivered");
        const auto& expected = languages[i];
        require([dialog.buttons[0].title isEqual:@(expected.play)] &&
                [dialog.buttons[1].title isEqual:@(expected.cancel)], "Buttons did not update");
        for (NSInteger row=0; row<5; ++row) {
            NSTextField* label = (NSTextField*)[grid cellAtColumnIndex:0 rowIndex:row].contentView;
            require([label.stringValue isEqual:@(expected.fields[row])], "Field did not update");
        }
        require([display.selectedItem.title isEqual:@(expected.fullscreen)] &&
                [fps.selectedItem.title isEqual:@(expected.uncapped)] &&
                [mode.selectedItem.title isEqual:@"SSR"] &&
                [[mode itemAtIndex:0].title isEqual:@(expected.standard)], "Selection changed or translation missing");
    }
    return response;
}

int main(int argc, char** argv) { @autoreleasepool {
    if (argc != 2) return 2;
    fs::path file = argv[1];
    NSDictionary* original = @{@"language":@"English", @"size":@"1920x1080"};
    require([original writeToFile:pathString(file) atomically:YES], "Could not create fixture");
    Method modal = class_getInstanceMethod(NSAlert.class, @selector(runModal));
    method_setImplementation(modal, reinterpret_cast<IMP>(exerciseForm));
    const Language* language = &languages[0];
    response = NSAlertSecondButtonReturn;
    require(settings(file, true, language)==nil && [[NSDictionary dictionaryWithContentsOfFile:pathString(file)] isEqual:original],
            "Cancel saved changes");
    response = NSAlertFirstButtonReturn;
    NSDictionary* saved = settings(file, true, language);
    require([saved isEqual:@{@"size":@"1920x1080", @"display":@"fullscreen", @"fps":@"0", @"mode":@"ssr", @"language":@"Hungarian"}]
            && [saved isEqual:settings(file, false, language)], "Launch did not preserve the selected values");
    return 0;
}}
