#import <AVFoundation/AVFoundation.h>

#include <QCoreApplication>
#include <QMetaObject>
#include <QPointer>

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

void requestMicrophoneAccess(QObject* context, const std::function<void()>& done) {
    const QPointer<QObject> target = context;
    const std::function<void()> callback = done;
    [AVCaptureDevice requestAccessForMediaType:AVMediaTypeAudio
                             completionHandler:^(BOOL) {
                               QMetaObject::invokeMethod(
                                   QCoreApplication::instance(),
                                   [target, callback] {
                                       if (target) {
                                           callback();
                                       }
                                   },
                                   Qt::QueuedConnection);
                             }];
}

}  // namespace emerick::app
