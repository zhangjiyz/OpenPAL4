#include "self_signed_update.h"
#include "launcher/ports/apple/apple_update.h"

namespace pal4::ios {
namespace {
void ShareIPA(UIViewController *presenter, UIView *anchor, NSURL *ipa) {
    if (!presenter.viewIfLoaded.window || presenter.presentedViewController) return;
    UIActivityViewController *sheet = [[UIActivityViewController alloc] initWithActivityItems:@[ipa]
                                                                         applicationActivities:nil];
    UIView *source = anchor.window == presenter.view.window ? anchor : presenter.view;
    sheet.popoverPresentationController.sourceView = source;
    sheet.popoverPresentationController.sourceRect = source.bounds;
    [presenter presentViewController:sheet animated:YES completion:nil];
}

void AfterChoice(UIAlertController *chooser, void (^action)(void)) {
    if (!chooser.presentingViewController) {
        action();
        return;
    }
    id<UIViewControllerTransitionCoordinator> transition = chooser.transitionCoordinator;
    if (chooser.isBeingDismissed && [transition animateAlongsideTransition:nil
        completion:^(id<UIViewControllerTransitionCoordinatorContext> context) { action(); }]) return;
    [chooser dismissViewControllerAnimated:YES completion:action];
}
}

void PresentSelfSignedUpdate(UIViewController *presenter, UIView *anchor, NSURL *verifiedPackage,
                             NSDictionary *asset) {
    if (!presenter.viewIfLoaded.window || presenter.presentedViewController || !verifiedPackage.isFileURL ||
        ![verifiedPackage.pathExtension isEqualToString:@"ipa"] ||
        ![verifiedPackage.lastPathComponent isEqual:asset[@"file"]] ||
        ![NSFileManager.defaultManager fileExistsAtPath:verifiedPackage.path]) return;

    using apple::IOSInstaller;
    NSURL *sideStore = apple::IOSInstallerURL(IOSInstaller::sideStore, asset);
    NSURL *altStore = apple::IOSInstallerURL(IOSInstaller::altStoreClassic, asset);
    UIApplication *app = UIApplication.sharedApplication;
    const bool hasSideStore = sideStore && [app canOpenURL:sideStore];
    const bool hasAltStore = altStore && [app canOpenURL:altStore];
    if (!hasSideStore && !hasAltStore) {
        ShareIPA(presenter, anchor, verifiedPackage);
        return;
    }

    UIAlertController *chooser = [UIAlertController alertControllerWithTitle:@"安装 iOS 更新"
        message:@"请用已配置的工具自签，或保存 IPA 后手动安装。"
        preferredStyle:UIAlertControllerStyleAlert];
    __weak UIAlertController *weakChooser = chooser;
    __weak UIViewController *weakPresenter = presenter;
    __weak UIView *weakAnchor = anchor;
    void (^share)(void) = ^{ ShareIPA(weakPresenter, weakAnchor, verifiedPackage); };
    auto addInstaller = [&](NSString *name, NSURL *link) {
        [chooser addAction:[UIAlertAction actionWithTitle:name style:UIAlertActionStyleDefault
            handler:^(UIAlertAction *selected) {
                AfterChoice(weakChooser, ^{
                    [app openURL:link options:@{} completionHandler:^(BOOL opened) {
                        if (!opened) share();
                    }];
                });
            }]];
    };
    if (hasSideStore) addInstaller(@"交给 SideStore", sideStore);
    if (hasAltStore) addInstaller(@"交给 AltStore Classic", altStore);
    [chooser addAction:[UIAlertAction actionWithTitle:@"保存或分享 IPA" style:UIAlertActionStyleDefault
        handler:^(UIAlertAction *selected) { AfterChoice(weakChooser, share); }]];
    [chooser addAction:[UIAlertAction actionWithTitle:@"取消" style:UIAlertActionStyleCancel handler:nil]];
    [presenter presentViewController:chooser animated:YES completion:nil];
}
}
