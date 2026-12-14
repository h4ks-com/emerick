#import <AVFoundation/AVFoundation.h>

#include <QMetaObject>
#include <QCoreApplication>
#include <utility>

#include "emerick/app/microphone_access.hpp"

namespace emerick::app {

MicrophoneAccess microphoneAccess() {
    switch ([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio]) {
        case AVAuthorizationStatusAuthorized:
            return MicrophoneAccess::allowed;
        case AVAuthorizationStatusNotDetermined:
            return MicrophoneAccess::undecided;
        case AVAuthorizationStatusDenied:
        case AVAuthorizationStatusRestricted:
            break;
    }
    return MicrophoneAccess::denied;
}

void requestMicrophoneAccess(const std::function<void()>& done) {
    [AVCaptureDevice requestAccessForMediaType:AVMediaTypeAudio
                             completionHandler:^(BOOL) {
                                 QMetaObject::invokeMethod(QCoreApplication::instance(), done, Qt::QueuedConnection);
                             }];
}

}  // namespace emerick::app
