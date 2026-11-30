#import "ShaderImage.h"
#import <QuickLookThumbnailing/QuickLookThumbnailing.h>

// Finder icons and thumbnails of ISF shaders: one frame of the shader, as the preview of ISFLab shows it.
@interface ISFLabThumbnailProvider : QLThumbnailProvider
@end

@implementation ISFLabThumbnailProvider

- (void)provideThumbnailForFileRequest:(QLFileThumbnailRequest *)request
                     completionHandler:(void (^)(QLThumbnailReply *, NSError *))handler {
    const CGSize maximum = request.maximumSize;
    const NSInteger pixels = (NSInteger)ceil(MAX(maximum.width, maximum.height) * request.scale);
    NSError *error = nil;
    CGImageRef image = ISFLabCreateShaderImage(request.fileURL, pixels, &error);
    if (!image) {
        handler(nil, error);
        return;
    }
    const CGFloat width = CGImageGetWidth(image), height = CGImageGetHeight(image);
    id frame = CFBridgingRelease(image); // kept alive by the drawing block
    const CGFloat fit = MIN(maximum.width / width, maximum.height / height);
    const CGSize size = CGSizeMake(round(width * fit), round(height * fit));
    handler([QLThumbnailReply replyWithContextSize:size drawingBlock:^BOOL(CGContextRef context) {
        CGContextSetInterpolationQuality(context, kCGInterpolationHigh);
        // The context may be in pixels (scale applied) rather than in points: fill whatever it covers.
        CGContextDrawImage(context, CGContextGetClipBoundingBox(context), (__bridge CGImageRef)frame);
        return YES;
    }], nil);
}

@end
