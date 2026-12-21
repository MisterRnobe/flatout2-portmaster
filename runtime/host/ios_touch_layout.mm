#include "ios_touch_layout.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace fo2ios {
namespace {
NSString* const preferencesKey = @"FO2TouchLayoutV1";
NSString* const autoHidePreference = @"FO2AutoHideTouchControls";
constexpr CGFloat minScale = 0.8;
constexpr CGFloat maxScale = 1.65;
constexpr std::array modes{TouchMode::Menu, TouchMode::Pause, TouchMode::Race,
                           TouchMode::StuntDriving, TouchMode::StuntFlight};

NSString* profileKey(TouchMode mode) {
    return [NSString stringWithUTF8String:touchModeKey(mode)];
}

NSString* controlKey(unsigned scan) {
    return [NSString stringWithFormat:@"%02x", scan];
}

NSDictionary* savedLayouts() {
    return [NSUserDefaults.standardUserDefaults dictionaryForKey:preferencesKey] ?: @{};
}

CGFloat number(id value, CGFloat fallback) {
    if (![value isKindOfClass:NSNumber.class]) return fallback;
    const CGFloat result = [value doubleValue];
    return std::isfinite(result) ? result : fallback;
}

struct Placement {
    CGFloat x, y, scale;
};

Placement placement(NSDictionary* profile, const TouchControl& control, CGRect area) {
    const CGFloat x = (CGRectGetMidX(control.defaultFrame) - CGRectGetMinX(area)) / area.size.width;
    const CGFloat y = (CGRectGetMidY(control.defaultFrame) - CGRectGetMinY(area)) / area.size.height;
    id entry = profile[controlKey(control.scan)];
    if (![entry isKindOfClass:NSDictionary.class]) return {x, y, 1};
    NSDictionary* position = entry;
    return {number(position[@"x"], x), number(position[@"y"], y),
            std::clamp(number(position[@"scale"], 1), minScale, maxScale)};
}

CGRect fittedFrame(const TouchControl& control, CGRect area, Placement position) {
    const CGFloat width = std::min(control.defaultFrame.size.width * position.scale, area.size.width);
    const CGFloat height = std::min(control.defaultFrame.size.height * position.scale, area.size.height);
    const CGFloat x = std::clamp(position.x * area.size.width - width / 2, CGFloat(0), area.size.width - width);
    const CGFloat y = std::clamp(position.y * area.size.height - height / 2, CGFloat(0), area.size.height - height);
    return CGRectMake(area.origin.x + x, area.origin.y + y, width, height);
}

NSDictionary* profile(NSDictionary* layouts, TouchMode mode) {
    id entry = layouts[profileKey(mode)];
    return [entry isKindOfClass:NSDictionary.class] ? entry : nil;
}
}

const char* touchModeKey(TouchMode mode) {
    switch (mode) {
        case TouchMode::Menu: return "menu";
        case TouchMode::Pause: return "pause";
        case TouchMode::Race: return "race";
        case TouchMode::StuntDriving: return "stunt-driving";
        case TouchMode::StuntFlight: return "stunt-flight";
    }
    return "menu";
}

CGRect touchArea(CGRect bounds, UIEdgeInsets safe) {
    return UIEdgeInsetsInsetRect(bounds, UIEdgeInsetsMake(
        std::max(CGFloat(12), safe.top + 8), std::max(CGFloat(20), safe.left + 10),
        std::max(CGFloat(18), safe.bottom + 8), std::max(CGFloat(20), safe.right + 10)));
}

std::vector<TouchControl> touchControls(TouchMode mode, CGRect area) {
    const CGFloat left = CGRectGetMinX(area), right = CGRectGetMaxX(area);
    const CGFloat bottom = CGRectGetMaxY(area), top = CGRectGetMinY(area);
    const CGFloat bw = 70, bh = 56, gap = 8;
    const bool menu = mode == TouchMode::Menu || mode == TouchMode::Pause;
    const bool flight = mode == TouchMode::StuntFlight;
    const bool stunt = flight || mode == TouchMode::StuntDriving;
    std::vector<TouchControl> controls;
    auto add = [&](NSString* title, TouchIcon icon, unsigned scan, CGFloat x, CGFloat y) {
        controls.push_back({title, icon, scan, CGRectMake(x, y, bw, bh)});
    };
    add(@"◀", TouchIcon::Left, 0xcb, left, bottom - bh);
    add(@"▶", TouchIcon::Right, 0xcd, left + 2 * (bw + gap), bottom - bh);
    if (menu || flight) {
        add(@"▲", TouchIcon::Up, 0xc8, left + bw + gap, bottom - 2 * bh - gap);
        add(@"▼", TouchIcon::Down, 0xd0, left + bw + gap, bottom - bh);
    }
    if (menu) {
        add(NSLocalizedString(@"OK", nil), TouchIcon::Enter, 0x1c, right - bw, bottom - bh);
        add(NSLocalizedString(@"Back", nil), TouchIcon::Escape, 0x01, right - 2 * bw - gap, bottom - bh);
    } else {
        if (flight) {
            add(NSLocalizedString(@"Nudge", nil), TouchIcon::Ragdoll, 0x1d, right - bw, bottom - bh);
        } else {
            add(NSLocalizedString(@"Accelerate", nil), TouchIcon::Up, 0xc8, right - bw, bottom - 2 * bh - gap);
            add(NSLocalizedString(@"Brake", nil), TouchIcon::Down, 0xd0, right - bw, bottom - bh);
            add(stunt ? NSLocalizedString(@"Eject", nil) : NSLocalizedString(@"Nitro", nil), stunt ? TouchIcon::Ragdoll : TouchIcon::Nitro, 0x1d, right - 2 * bw - gap, bottom - bh);
        }
        add(NSLocalizedString(@"Reset car", nil), TouchIcon::Reset, 0x13, left, top);
        add(NSLocalizedString(@"Pause", nil), TouchIcon::Pause, 0x01, right - bw, top);
        if (stunt) add(NSLocalizedString(@"Skip", nil), TouchIcon::Enter, 0x1c, right - 2 * bw - gap, top);
    }
    return controls;
}

CGRect touchFrame(TouchMode mode, const TouchControl& control, CGRect area) {
    return fittedFrame(control, area, placement(profile(savedLayouts(), mode), control, area));
}

bool autoHideTouchControls() {
    return [NSUserDefaults.standardUserDefaults boolForKey:autoHidePreference];
}
}

using namespace fo2ios;

@interface FO2TouchEditor : UIView
- (instancetype)initWithFrame:(CGRect)frame close:(void (^)(bool))close;
@end

@implementation FO2TouchEditor {
    void (^_close)(bool);
    NSMutableDictionary* _draft;
    UISegmentedControl* _modes;
    UISwitch* _autoHide;
    UIStackView* _visibility;
    UIStackView* _toolbar;
    UIButton* _choose;
    UISlider* _size;
    UIView* _canvas;
    NSMutableArray<UIButton*>* _buttons;
    NSUInteger _selected;
    CGRect _gameArea;
    CGFloat _previewScale;
    CGPoint _dragOrigin;
}

- (UIButton*)command:(NSString*)title action:(SEL)action {
    UIButton* button = [UIButton buttonWithType:UIButtonTypeSystem];
    [button setTitle:title forState:UIControlStateNormal];
    button.titleLabel.font = [UIFont systemFontOfSize:15 weight:UIFontWeightMedium];
    [button addTarget:self action:action forControlEvents:UIControlEventTouchUpInside];
    [button setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    return button;
}

- (instancetype)initWithFrame:(CGRect)frame close:(void (^)(bool))close {
    if (!(self = [super initWithFrame:frame])) return nil;
    _close = [close copy];
    _draft = [savedLayouts() mutableCopy];
    if (@available(iOS 13.0,*)) self.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    self.backgroundColor = [UIColor colorWithWhite:0.09 alpha:1];
    self.accessibilityViewIsModal = YES;
    self.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;

    _modes = [[UISegmentedControl alloc] initWithItems:@[NSLocalizedString(@"Menu", nil), NSLocalizedString(@"Pause", nil), NSLocalizedString(@"Race", nil), NSLocalizedString(@"Stunt", nil), NSLocalizedString(@"Flight", nil)]];
    _modes.accessibilityIdentifier = @"touch-layout-modes";
    _modes.selectedSegmentIndex = 2;
    [_modes addTarget:self action:@selector(rebuildPreview) forControlEvents:UIControlEventValueChanged];
    [self addSubview:_modes];

    _autoHide = [UISwitch new];
    _autoHide.on = autoHideTouchControls();
    _autoHide.accessibilityLabel = NSLocalizedString(@"Hide buttons with keyboard or controller", nil);
    _autoHide.accessibilityIdentifier = @"touch-layout-auto-hide";
    UILabel* visibilityLabel = [UILabel new];
    visibilityLabel.text = _autoHide.accessibilityLabel;
    visibilityLabel.font = [UIFont preferredFontForTextStyle:UIFontTextStyleSubheadline];
    visibilityLabel.numberOfLines = 2;
    visibilityLabel.adjustsFontSizeToFitWidth = YES;
    visibilityLabel.minimumScaleFactor = 0.75;
    visibilityLabel.isAccessibilityElement = NO;
    _visibility = [[UIStackView alloc] initWithArrangedSubviews:@[visibilityLabel, _autoHide]];
    _visibility.alignment = UIStackViewAlignmentCenter;
    _visibility.spacing = 8;
    [self addSubview:_visibility];

    _canvas = [UIView new];
    _canvas.backgroundColor = [UIColor colorWithWhite:0.16 alpha:1];
    _canvas.layer.cornerRadius = 12;
    [self addSubview:_canvas];

    _choose = [UIButton buttonWithType:UIButtonTypeSystem];
    if (@available(iOS 14.0,*)) _choose.showsMenuAsPrimaryAction = YES;
    else [_choose addTarget:self action:@selector(nextButton) forControlEvents:UIControlEventTouchUpInside];
    _choose.titleLabel.adjustsFontSizeToFitWidth = YES;
    _choose.titleLabel.minimumScaleFactor = 0.65;
    _choose.accessibilityIdentifier = @"touch-layout-select";
    [_choose.widthAnchor constraintEqualToConstant:86].active = YES;
    _size = [UISlider new];
    _size.minimumValue = minScale;
    _size.maximumValue = maxScale;
    _size.accessibilityLabel = NSLocalizedString(@"Button size", nil);
    _size.accessibilityIdentifier = @"touch-layout-size";
    [_size addTarget:self action:@selector(resize) forControlEvents:UIControlEventValueChanged];

    UIButton* reset = [self command:NSLocalizedString(@"Reset", nil) action:@selector(resetMode)];
    [reset setAccessibilityLabel:NSLocalizedString(@"Reset layout for this mode", nil)];
    UIButton* cancel = [self command:NSLocalizedString(@"Cancel", nil) action:@selector(cancel)];
    UIButton* save = [self command:NSLocalizedString(@"Save", nil) action:@selector(save)];
    _toolbar = [[UIStackView alloc] initWithArrangedSubviews:@[_choose, _size, reset, cancel, save]];
    _toolbar.spacing = 14;
    [self addSubview:_toolbar];
    [self rebuildPreview];
    return self;
}

- (TouchMode)mode { return modes[_modes.selectedSegmentIndex]; }

- (void)layoutSubviews {
    [super layoutSubviews];
    CGRect safe = self.bounds;
    if (@available(iOS 11.0,*)) safe = self.safeAreaLayoutGuide.layoutFrame;
    const CGFloat x = CGRectGetMinX(safe) + 12;
    const CGFloat y = CGRectGetMinY(safe) + 4;
    const CGFloat width = CGRectGetWidth(safe) - 24;
    const CGFloat bottom = CGRectGetMaxY(safe) - 4;
    _modes.frame = CGRectMake(x, y, width, 34);
    _visibility.frame = CGRectMake(x, y + 39, width, 34);
    _toolbar.frame = CGRectMake(x, bottom - 44, width, 44);
    UIEdgeInsets insets=UIEdgeInsetsZero;
    if (@available(iOS 11.0,*)) insets=self.safeAreaInsets;
    _gameArea = touchArea(self.bounds, insets);
    const CGRect available = CGRectMake(x, y + 79, width, bottom - y - 131);
    if (CGRectIsEmpty(_gameArea) || CGRectIsEmpty(available)) return;
    _previewScale = std::min(available.size.width / _gameArea.size.width,
                             available.size.height / _gameArea.size.height);
    const CGSize size = CGSizeMake(_gameArea.size.width * _previewScale, _gameArea.size.height * _previewScale);
    _canvas.frame = CGRectMake(CGRectGetMidX(available) - size.width / 2,
                               CGRectGetMidY(available) - size.height / 2, size.width, size.height);
    [self placeButtons];
}

- (void)placeButtons {
    if (CGRectIsEmpty(_gameArea)) return;
    const auto controls = touchControls(self.mode, _gameArea);
    NSDictionary* current = profile(_draft, self.mode);
    for (NSUInteger i = 0; i < _buttons.count; ++i) {
        const CGRect frame = fittedFrame(controls[i], _gameArea, placement(current, controls[i], _gameArea));
        UIButton* button = _buttons[i];
        button.frame = CGRectMake((frame.origin.x - _gameArea.origin.x) * _previewScale,
                                  (frame.origin.y - _gameArea.origin.y) * _previewScale,
                                  frame.size.width * _previewScale, frame.size.height * _previewScale);
    }
    _size.value = placement(current, controls[_selected], _gameArea).scale;
}

- (void)rebuildPreview {
    for (UIButton* button in _buttons) [button removeFromSuperview];
    _buttons = [NSMutableArray new];
    const auto controls = touchControls(self.mode, _gameArea);
    for (const auto& control : controls) {
        UIButton* button = [UIButton buttonWithType:UIButtonTypeSystem];
        [button setTitle:control.title forState:UIControlStateNormal];
        [button setTitleColor:UIColor.whiteColor forState:UIControlStateNormal];
        button.titleLabel.font = [UIFont systemFontOfSize:14 weight:UIFontWeightSemibold];
        button.titleLabel.adjustsFontSizeToFitWidth = YES;
        button.titleLabel.minimumScaleFactor = 0.65;
        applyTouchIcon(button, control.icon, control.title);
        button.layer.cornerRadius = 8;
        button.tag = _buttons.count;
        button.accessibilityIdentifier = [@"touch-layout-preview-" stringByAppendingString:controlKey(control.scan)];
        [button addTarget:self action:@selector(selectButton:) forControlEvents:UIControlEventTouchUpInside];
        [button addGestureRecognizer:[[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(drag:)]];
        [_buttons addObject:button];
        [_canvas addSubview:button];
    }
    [self selectButton:_buttons.firstObject];
}

- (void)nextButton {
    for (NSUInteger i=0;i<_buttons.count;++i)
        if (_buttons[i].tag==_selected) {
            [self selectButton:_buttons[(i+1)%_buttons.count]];
            return;
        }
}

- (void)selectButton:(UIButton*)button {
    _selected = button.tag;
    [_canvas bringSubviewToFront:button];
    [_choose setTitle:button.accessibilityLabel forState:UIControlStateNormal];
    NSMutableArray* items = [NSMutableArray new];
    __weak FO2TouchEditor* editor = self;
    for (UIButton* candidate in _buttons) {
        const bool selected = candidate == button;
        candidate.backgroundColor = selected ? [UIColor colorWithRed:0.13 green:0.37 blue:0.71 alpha:1]
                                             : [UIColor colorWithWhite:0.31 alpha:1];
        if (@available(iOS 14.0,*)) {
            UIAction* action = [UIAction actionWithTitle:candidate.accessibilityLabel image:nil identifier:nil
                                               handler:^(UIAction*) { [editor selectButton:candidate]; }];
            action.state = selected ? UIMenuElementStateOn : UIMenuElementStateOff;
            [items addObject:action];
        }
    }
    if (@available(iOS 14.0,*)) _choose.menu = [UIMenu menuWithTitle:NSLocalizedString(@"Button", nil) children:items];
    [self placeButtons];
}

- (void)store:(Placement)position {
    const auto controls = touchControls(self.mode, _gameArea);
    const auto& control = controls[_selected];
    const CGRect frame = fittedFrame(control, _gameArea, position);
    NSMutableDictionary* current = [profile(_draft, self.mode) mutableCopy] ?: [NSMutableDictionary new];
    current[controlKey(control.scan)] = @{
        @"x": @((CGRectGetMidX(frame) - _gameArea.origin.x) / _gameArea.size.width),
        @"y": @((CGRectGetMidY(frame) - _gameArea.origin.y) / _gameArea.size.height),
        @"scale": @(position.scale)
    };
    _draft[profileKey(self.mode)] = current;
    [self placeButtons];
}

- (void)resize {
    if (CGRectIsEmpty(_gameArea)) return;
    const auto controls = touchControls(self.mode, _gameArea);
    Placement position = placement(profile(_draft, self.mode), controls[_selected], _gameArea);
    position.scale = _size.value;
    [self store:position];
}

- (void)drag:(UIPanGestureRecognizer*)gesture {
    if (_previewScale <= 0) return;
    UIButton* button = (UIButton*)gesture.view;
    if (gesture.state == UIGestureRecognizerStateBegan) {
        [self selectButton:button];
        _dragOrigin = button.center;
    }
    if (gesture.state != UIGestureRecognizerStateBegan &&
        gesture.state != UIGestureRecognizerStateChanged &&
        gesture.state != UIGestureRecognizerStateEnded) return;
    const CGPoint change = [gesture translationInView:_canvas];
    const CGPoint center = CGPointMake(_dragOrigin.x + change.x, _dragOrigin.y + change.y);
    const Placement position{center.x / _canvas.bounds.size.width, center.y / _canvas.bounds.size.height, _size.value};
    [self store:position];
}

- (void)resetMode {
    [_draft removeObjectForKey:profileKey(self.mode)];
    [self placeButtons];
}

- (void)save {
    [NSUserDefaults.standardUserDefaults setObject:_draft forKey:preferencesKey];
    [NSUserDefaults.standardUserDefaults setBool:_autoHide.isOn forKey:autoHidePreference];
    _close(true);
}

- (void)cancel { _close(false); }
@end

UIView* fo2ios::touchLayoutEditor(CGRect frame, void (^close)(bool)) {
    return [[FO2TouchEditor alloc] initWithFrame:frame close:close];
}
