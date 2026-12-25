// macOS services of the editor: the open and save panels, URLs and the settings folder.

#include "../editor_platform.h"

#import <Cocoa/Cocoa.h>

#if !__has_feature(objc_arc)
#error "editor_platform_mac.mm needs ARC (-fobjc-arc)"
#endif

namespace opeq::platform
{

namespace
{

NSString* ToNs(const std::string& utf8)
{
    NSString* s = [NSString stringWithUTF8String:utf8.c_str()];
    return s ? s : @"";
}

/// "*.wav" -> "wav"; patterns without an extension ("*") allow every file.
NSArray<NSString*>* Extensions(const std::vector<std::string>& patterns)
{
    NSMutableArray<NSString*>* list = [NSMutableArray array];
    for (const std::string& p : patterns)
    {
        const size_t dot = p.rfind('.');
        if (dot == std::string::npos || dot + 1 >= p.size()) return nil;
        [list addObject:ToNs(p.substr(dot + 1))];
    }
    return list.count > 0 ? list : nil;
}

} // namespace

std::string PickFile(void* nativeParent, const std::string& title, const std::string& filterName, const std::vector<std::string>& patterns)
{
    (void)nativeParent;
    (void)filterName;
    std::string result;
    @autoreleasepool
    {
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        panel.canChooseFiles = YES;
        panel.canChooseDirectories = NO;
        panel.allowsMultipleSelection = NO;
        panel.message = ToNs(title); // modern panels do not show the title
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        // allowedContentTypes needs macOS 11; the plugin runs on 10.15 too
        if (NSArray<NSString*>* ext = Extensions(patterns)) panel.allowedFileTypes = ext;
#pragma clang diagnostic pop
        // App-modal: the editor wants the answer synchronously (it is asked after a frame was drawn).
        NSWindow* hostWindow = [NSApp keyWindow];
        const NSModalResponse response = [panel runModal];
        [hostWindow makeKeyWindow]; // give the keyboard back to the window with the editor
        const char* p = response == NSModalResponseOK ? panel.URL.fileSystemRepresentation : nullptr;
        if (p) result = p;
    }
    return result;
}

std::string PickSaveFile(void* nativeParent, const std::string& title, const std::string& filterName, const std::string& extension,
                         const std::string& suggestedName)
{
    (void)nativeParent;
    (void)filterName;
    std::string result;
    @autoreleasepool
    {
        NSSavePanel* panel = [NSSavePanel savePanel];
        panel.message = ToNs(title);
        panel.nameFieldStringValue = ToNs(suggestedName + "." + extension);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        panel.allowedFileTypes = @[ ToNs(extension) ];
#pragma clang diagnostic pop
        NSWindow* hostWindow = [NSApp keyWindow];
        const NSModalResponse response = [panel runModal];
        [hostWindow makeKeyWindow];
        const char* p = response == NSModalResponseOK ? panel.URL.fileSystemRepresentation : nullptr;
        if (p) result = p;
    }
    return result;
}

void OpenUrl(const char* url)
{
    if (!url) return;
    @autoreleasepool
    {
        NSString* s = [NSString stringWithUTF8String:url];
        NSURL* u = s ? [NSURL URLWithString:s] : nil;
        if (u) [[NSWorkspace sharedWorkspace] openURL:u];
    }
}

std::string SettingsFolder()
{
    @autoreleasepool
    {
        NSString* base = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject;
        const char* p = base ? [base stringByAppendingPathComponent:@"OParametricEQ8"].fileSystemRepresentation : nullptr;
        return p ? std::string(p) : std::string();
    }
}

} // namespace opeq::platform
