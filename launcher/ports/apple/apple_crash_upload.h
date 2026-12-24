#pragma once

#import <Foundation/Foundation.h>

namespace pal4::apple {
// A locally recorded interruption is not necessarily a crash. Never upload on discovery.
bool HasPendingReport(NSURL *file);
// Read-only preview of exactly what would be sent. Returns nil for a missing,
// malformed or already acknowledged report.
NSData *PendingReportPayload(NSURL *file, NSString **identifier);
// Call only after confirmation. The original file remains available for export.
// Completion runs on the main queue.
void UploadReport(NSURL *file, void (^completion)(BOOL ok, NSString *message));
} // namespace pal4::apple
