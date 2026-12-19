#include "Hardware.h"

#import <Metal/Metal.h>
namespace wp::gpu {
void metalProbe(Hardware &h)
{
    @autoreleasepool {
        NSArray<id<MTLDevice>> *devices = MTLCopyAllDevices();
        for (id<MTLDevice> device in devices) {
            Adapter a { "Metal", QString::fromNSString(device.name) };
            a.compute = true;
            a.formats = { "RGBA8", "BGRA8", "RGBA16F" };
            a.id = QString::number(device.registryID);
            h.devices.append(a);
        }
#if !__has_feature(objc_arc)
        [devices release];
#endif
    }
}
}
