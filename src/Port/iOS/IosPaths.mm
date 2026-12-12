// The app's folders (IosPort.h).
#import <Foundation/Foundation.h>
#include "Port/iOS/IosPort.h"

namespace port
{
namespace ios
{
    std::string DocumentsFolder()
    {
        @autoreleasepool
        {
            NSURL* pUrl = [[NSFileManager defaultManager] URLsForDirectory:NSDocumentDirectory
                                                                 inDomains:NSUserDomainMask].firstObject;
            return pUrl ? std::string(pUrl.fileSystemRepresentation) : std::string();
        }
    }

    std::string BundleFolder()
    {
        @autoreleasepool
        {
            return std::string([NSBundle mainBundle].bundlePath.fileSystemRepresentation);
        }
    }
}
}
