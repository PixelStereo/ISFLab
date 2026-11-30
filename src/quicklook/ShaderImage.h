#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>

// The Quick Look extensions render shaders themselves, with the engine of ISFLab and the Qt of the application that
// contains them: their sandbox does not let them start a process. Rendering happens on the main thread, where Qt
// lives. A file that is not an ISF shader returns nil and an error, so that Quick Look keeps its own icon.

// One frame of the shader, at most maxSize pixels wide (see ShaderThumbnail::fromFile).
FOUNDATION_EXTERN CGImageRef ISFLabCreateShaderImage(NSURL *shader, NSInteger maxSize, NSError **error) CF_RETURNS_RETAINED;

// An HTML page about the shader: a frame (PNG, shown as "cid:frame.png") above its description, credit, categories
// and inputs.
FOUNDATION_EXTERN NSString *ISFLabShaderPage(NSURL *shader, NSInteger maxSize, NSData **frame, NSError **error);
