#import "ShaderImage.h"
#import <QuickLookUI/QuickLookUI.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

// The space-bar preview of ISF shaders: a frame of the shader above its description, credit, categories and inputs.
@interface ISFLabPreviewProvider : QLPreviewProvider <QLPreviewingController>
@end

@implementation ISFLabPreviewProvider

- (void)providePreviewForFileRequest:(QLFilePreviewRequest *)request
                   completionHandler:(void (^)(QLPreviewReply *, NSError *))handler {
    NSURL *shader = request.fileURL;
    handler([[QLPreviewReply alloc] initWithDataOfContentType:UTTypeHTML contentSize:CGSizeMake(800, 720)
        dataCreationBlock:^NSData *(QLPreviewReply *reply, NSError **error) {
            NSData *frame = nil;
            NSString *page = ISFLabShaderPage(shader, 1280, &frame, error);
            if (!page) return nil;
            reply.attachments = @{@"frame.png": [[QLPreviewReplyAttachment alloc] initWithData:frame
                                                                                   contentType:UTTypePNG]};
            return [page dataUsingEncoding:NSUTF8StringEncoding];
        }], nil);
}

@end
