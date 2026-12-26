#include "CloudFile.h"
#import <Foundation/Foundation.h>
#include <sys/stat.h>

namespace CloudFile
{
bool isPlaceholder(const juce::File& file)
{
    struct stat info;
    return stat(file.getFullPathName().toRawUTF8(), &info) == 0 && (info.st_flags & SF_DATALESS) != 0;
}

bool fetch(const juce::File& file)
{
    @autoreleasepool
    {
        NSURL* url = [NSURL fileURLWithPath: [NSString stringWithUTF8String: file.getFullPathName().toRawUTF8()]];
        [[NSFileManager defaultManager] startDownloadingUbiquitousItemAtURL: url error: nil];
        // The download runs in the system, not here, so this is only a wait: up to two minutes.
        for (int i = 0; i < 480 && isPlaceholder(file); ++i)
            [NSThread sleepForTimeInterval: 0.25];
        return ! isPlaceholder(file);
    }
}
}
