//
//  OxoWinDrumsBrowser.h
//  The BROWSER panel of the Windows editor — the C++ twin of
//  `DrumsBrowserPanel` (Shared/DrumsBrowserView.swift): Simple's LOAD
//  SAMPLE dialog shrunk into the top-left zone and always visible. Two
//  columns: FOLDERS (four titled sections, mac `DrumsLibrary.BrowserSection`:
//  FACTORY, USER, PACKS — one row per pack —, FAVOURITES = the bookmarked
//  folders with ADD / x) beside FILES (the parent row, sub-folders first,
//  then the browsable files, names only). Each list has a BOTTOM BAR:
//  FOLDERS: ADD; FILES: AUTOLOAD / the preview level (while PREVIEW is on) /
//  PREVIEW (the speaker).
//
//  The VIEW only draws and reports: the editor owns the listing (`Model`)
//  and the rules (what a click / double-click loads, AUTOLOAD, the previews,
//  the multi-selection). Ctrl-click / Shift-click come through as modifiers
//  on `onPickFile`; a press that travels on a file row = `onDragFiles(row)`
//  (the editor starts the system drag of the selected files); right-click =
//  `onRowMenu(row, point)` ("Show in Explorer", a sub-folder: "Add to
//  favourites" first; the PACKS title = folder -2, the Packs folder). A favourite FOLDERS row re-sorts by drag
//  (`onMoveFolder`, live; `onMoveFolderEnd` persists). The FILES title bar carries a REFRESH button before
//  the title (`onRefresh`) and the SEARCH field on the right: the panel
//  draws the well + icon, the editor parks a `DrumsBrowserSearchEdit` over
//  `SearchEditRect()` and filters the listing (mac `browserSearch`).
//

#pragma once

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

#include "OxoWinDrumsLayout.h"
#include "OxoWinDrumsPads.h"
#include "OxoWinUi.h"
#include "vstgui/lib/controls/ctextedit.h"
#include "vstgui/lib/cview.h"
#include "vstgui/lib/events.h"

namespace oxo {
namespace vst3 {
namespace winui {

// The search field's platform edit: reports focus BEFORE the platform
// control is created, so the editor can set the colours it is built with
// (Win32 paints its background with the brush made at creation).
class DrumsBrowserSearchEdit : public VSTGUI::CTextEdit {
public:
    using VSTGUI::CTextEdit::CTextEdit;
    std::function<void(bool focused)> onFocusChanged;

    void takeFocus() override {
        if (onFocusChanged) onFocusChanged(true);
        VSTGUI::CTextEdit::takeFocus();
    }
    void looseFocus() override {
        VSTGUI::CTextEdit::looseFocus();
        if (onFocusChanged) onFocusChanged(false);
    }
};

class DrumsBrowserPanel : public VSTGUI::CView {
public:
    enum class Icon { kParent, kFolder, kAudio, kCloud, kPreset, kTrack, kKit, kPad };

    struct FolderEntry {
        std::string name;
        bool selected = false;
        bool deletable = false;
        int section = 0;             // 0 FACTORY, 1 USER, 2 PACKS, 3 FAVOURITES (`kSectionTitles`)
    };
    static constexpr int kSectionCount = 4;
    static constexpr const char *kSectionTitles[kSectionCount] = {"FACTORY", "USER", "PACKS", "FAVOURITES"};
    struct FileEntry {
        std::string name;
        Icon icon = Icon::kAudio;
        bool selected = false;
        bool enabled = true;
        bool isDirectory = false;
    };
    struct Model {
        std::vector<FolderEntry> folders;
        std::vector<FileEntry> files;
        std::string subtitle;        // the FILES header's folder name
        std::string emptyMessage;    // drawn in the FILES list instead of rows ("Factory library is missing")
        bool canGoToParent = false;
        bool searchHasText = false;  // the icon = a clear button
        bool searchLit = false;      // the well in the accent (a filter on, or the field being edited)
        bool autoload = true;
        bool preview = false;
        int monitorLevel = 71;       // 0..100, shown while previewing
        bool showFactoryBanner = false;
    };

    DrumsBrowserPanel() : VSTGUI::CView(DL::kBrowser.rect()) {}

    std::function<void(int index)> onSelectFolder;
    std::function<void(int index)> onRemoveFolder;
    std::function<void()> onAddFolder;
    std::function<void()> onParent;
    // `modifiers`: bit 0 = Ctrl (the mac's Cmd), bit 1 = Shift.
    std::function<void(int index, int modifiers)> onPickFile;
    std::function<void(int index)> onDragFiles;
    // Right-click on a folder (`folder` >= 0) or a file row (`file` >= 0, -1
    // = the parent row) at `point` (frame coordinates).
    std::function<void(int folder, int file, const VSTGUI::CPoint &point)> onRowMenu;
    std::function<void()> onToggleAutoload;
    std::function<void()> onTogglePreview;
    std::function<void(int level)> onMonitorLevel;
    std::function<void()> onRefresh;
    // FAVOURITES re-sort: a pressed favourite row dragged = `onMoveFolder(
    // from, to)` (folder rows, live, among the favourites), the release =
    // `onMoveFolderEnd` (persist); a press without travel = onSelectFolder.
    std::function<void(int from, int to)> onMoveFolder;
    std::function<void()> onMoveFolderEnd;
    // The closed-hand cursor from the press to the release.
    std::function<void(bool grabbing)> onFolderDragCursor;
    // A press on the search well outside the parked edit: `onIcon` = on the
    // magnifier / clear icon.
    std::function<void(bool onIcon)> onSearchWell;
    std::function<void()> onFactoryBanner;
    std::function<void(bool pointing)> onBannerHoverCursor;
    // A cut row name shows in full here (mac `oxoTruncationTooltip`); the
    // editor's frame-wide view, set after both are built.
    TooltipView *tooltips = nullptr;

    void setFactoryBannerBitmap(VSTGUI::SharedPointer<VSTGUI::CBitmap> bitmap) {
        factoryBannerBitmap_ = std::move(bitmap);
        fileScroll_ = ClampScrollHeight(fileScroll_, DL::Browser::kFiles.rect(), FilesContentHeight());
        invalid();
    }

    static VSTGUI::CRect LibraryIconRect() {
        const VSTGUI::CRect h = DL::Browser::kFoldersHeader.rect();
        const double left = h.left + DL::Browser::kSideMargin;
        const double top = h.getCenter().y - 4.0;
        return VSTGUI::CRect(left, top, left + 10.0, top + 8.0);
    }
    // The rows' icon column (the title lines up with the names).
    static VSTGUI::CRect RefreshRect() {
        const VSTGUI::CRect h = DL::Browser::kFilesHeader.rect();
        const double left = h.left + DL::Browser::kSideMargin;
        return VSTGUI::CRect(left, h.top + 3.0, left + DL::Browser::kIconColumnWidth, h.bottom - 3.0);
    }
    // The footers' ADD / AUTOLOAD chips (also the help tips' zones).
    static VSTGUI::CRect AddChipRect() {
        const VSTGUI::CRect f = DL::Browser::kFoldersFooter.rect();
        const double left = f.left + DL::Browser::kSideMargin;
        return VSTGUI::CRect(left, f.top + 3.0, left + 30.0, f.top + 17.0);
    }
    static VSTGUI::CRect AutoloadChipRect() {
        const VSTGUI::CRect f = DL::Browser::kFilesFooter.rect();
        const double left = f.left + DL::Browser::kSideMargin;
        return VSTGUI::CRect(left, f.top + 3.0, left + 60.0, f.top + 17.0);
    }
    static VSTGUI::CRect SearchFieldRect() { return DL::Browser::kSearchField.rect(); }
    static VSTGUI::CRect SearchIconRect() {
        const VSTGUI::CRect f = SearchFieldRect();
        return VSTGUI::CRect(f.right - 17.0, f.top, f.right - 3.0, f.bottom);
    }
    // Where the editor parks the edit.
    static VSTGUI::CRect SearchEditRect() {
        const VSTGUI::CRect f = SearchFieldRect();
        return VSTGUI::CRect(f.left + 8.0, f.top, SearchIconRect().left - 2.0, f.bottom);
    }

    void setModel(Model model) {
        model_ = std::move(model);
        folderCut_.assign(model_.folders.size(), false);
        fileCut_.assign(model_.files.size(), false);
        SetTooltip({}, {}, {});
        RebuildFolderLines();
        folderScroll_ = ClampScroll(folderScroll_, DL::Browser::kFolders.rect(), (int)folderLines_.size());
        fileScroll_ = ClampScrollHeight(fileScroll_, DL::Browser::kFiles.rect(), FilesContentHeight());
        if (!HasFactoryBanner()) SetBannerHover(false);
        invalid();
    }
    const Model &model() const { return model_; }

    // A listing in flight (the editor's RebuildBrowserFilesAsync): the rows
    // on screen are the previous folder's — inert, drawn at `alpha` (the
    // editor fades it to 0.75 after a beat).
    void setFilesBusy(bool busy, double alpha) {
        if (busy == filesBusy_ && alpha == filesAlpha_) return;
        filesBusy_ = busy;
        filesAlpha_ = alpha;
        if (busy) SetTooltip({}, {}, {});
        invalidRect(DL::Browser::kFiles.rect());
    }

    // A folder change: the list opens at its top.
    void scrollFilesToTop() {
        fileScroll_ = 0.0;
        invalid();
    }

    // Arrow-key stepping: the row scrolled into view with the smallest move.
    void revealFileRow(int index) {
        const VSTGUI::CRect list = DL::Browser::kFiles.rect();
        const double top = index * DL::Browser::kRowHeight;
        if (top < fileScroll_) fileScroll_ = top;
        else if (top + DL::Browser::kRowHeight > fileScroll_ + list.getHeight()) {
            fileScroll_ = top + DL::Browser::kRowHeight - list.getHeight();
        }
        fileScroll_ = ClampScrollHeight(fileScroll_, list, FilesContentHeight());
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        namespace B = DL::Browser;
        FillRound(context, B::kFoldersColumn.rect(), 8.0, T.browserBg);
        FillRound(context, B::kFilesColumn.rect(), 8.0, T.browserBg);
        DrawHeader(context, B::kFoldersHeader.rect(), "FOLDERS", "", LibraryIconRect().getWidth() + 5.0);
        DrawLibraryIcon(context, LibraryIconRect());
        DrawHeader(context, B::kFilesHeader.rect(), "FILES", model_.subtitle,
                   RefreshRect().getWidth(), B::kSearchFieldWidth - (B::kSideMargin - B::kSearchFieldInset) + 6.0);
        context->setFont(SystemBold(8.0));
        filesTitleWidth_ = SpacedStringWidth(context, "FILES", 1.2);
        if (ButtonLit(PressButton::kRefresh)) {
            VSTGUI::CRect tint = RefreshZoneRect();
            tint.left -= 4.0;
            tint.right += 4.0;
            FillRound(context, tint, 2.0, Fade(T.browserText, 0.15));
        }
        DrawRefreshIcon(context, RefreshRect());
        DrawSearchWell(context);
        // Footers: the title bar's chrome with the line on top.
        {
            const VSTGUI::CRect footer = B::kFoldersFooter.rect();
            context->setFillColor(T.browserLine);
            context->drawRect(VSTGUI::CRect(footer.left, footer.top, footer.right, footer.top + 1.0), VSTGUI::kDrawFilled);
            addChip_ = AddChipRect();
            DrumsPadsPanel::DrawBrowserChip(context, addChip_, false, false, "ADD");
        }
        {
            const VSTGUI::CRect footer = B::kFilesFooter.rect();
            context->setFillColor(T.browserLine);
            context->drawRect(VSTGUI::CRect(footer.left, footer.top, footer.right, footer.top + 1.0), VSTGUI::kDrawFilled);
            autoloadChip_ = AutoloadChipRect();
            DrumsPadsPanel::DrawBrowserChip(context, autoloadChip_, model_.autoload, false, "AUTOLOAD");
            previewChip_ = VSTGUI::CRect(footer.right - B::kSideMargin - 22.0, footer.top + 3.0, footer.right - B::kSideMargin, footer.top + 17.0);
            DrumsPadsPanel::DrawBrowserChip(context, previewChip_, model_.preview, true, "");
            levelBar_ = VSTGUI::CRect();
            if (model_.preview) {
                // `OxoAuditionMonitorBar` 40 x 10: track + fill in the accent.
                levelBar_ = VSTGUI::CRect(previewChip_.left - 6.0 - 40.0, footer.top + 5.0, previewChip_.left - 6.0, footer.top + 15.0);
                FillRound(context, levelBar_, 2.0, Fade(T.browserText, 0.15));
                const double w = levelBar_.getWidth() * std::clamp(model_.monitorLevel, 0, 100) / 100.0;
                FillRound(context, VSTGUI::CRect(levelBar_.left, levelBar_.top, levelBar_.left + w, levelBar_.bottom), 2.0, T.accent);
            }
        }
        // Folder rows
        {
            const VSTGUI::CRect list = B::kFolders.rect();
            context->saveGlobalState();
            context->setClipRect(list);
            for (std::size_t line = 0; line < folderLines_.size(); ++line) {
                const VSTGUI::CRect row = RowRect(list, (int)line, folderScroll_);
                if (row.bottom < list.top || row.top > list.bottom) continue;
                const FolderLine &entry = folderLines_[line];
                if (entry.folder < 0) {
                    // A section TITLE (the column title's type, dimmed) or an
                    // empty section's hint (mac `sectionTitle`).
                    const VSTGUI::CRect text(row.left + B::kSideMargin, row.top, row.right - B::kSideMargin, row.bottom);
                    if (entry.hint) {
                        context->setFont(SystemNormal(11.0));
                        context->setFontColor(Fade(T.browserText, 0.4));
                        context->drawString("Add a folder", text, VSTGUI::kLeftText);
                    } else {
                        context->setFillColor(Fade(T.browserText, 0.05));
                        context->drawRect(row, VSTGUI::kDrawFilled);
                        context->setFont(SystemBold(8.0));
                        context->setFontColor(Fade(T.browserText, 0.55));
                        DrawSpacedStringAligned(context, kSectionTitles[entry.section], text, 1.2, VSTGUI::kLeftText);
                    }
                    context->setFillColor(T.browserLine);
                    context->drawRect(VSTGUI::CRect(row.left, row.bottom - 1.0, row.right, row.bottom), VSTGUI::kDrawFilled);
                    continue;
                }
                const FolderEntry &folder = model_.folders[(std::size_t)entry.folder];
                if (folder.selected) {
                    context->setFillColor(T.accent);
                    context->drawRect(row, VSTGUI::kDrawFilled);
                }
                const VSTGUI::CColor fg = folder.selected ? T.accentText : T.browserText;
                VSTGUI::CRect text(row.left + B::kSideMargin, row.top, row.right - B::kSideMargin - (folder.deletable ? 18.0 : 0.0), row.bottom);
                context->setFont(folder.selected ? SystemSemibold(11.0) : SystemNormal(11.0));
                context->setFontColor(fg);
                const std::string shown = EllipsizeMiddle(context, folder.name, text.getWidth());
                folderCut_[(std::size_t)entry.folder] = shown != folder.name;
                context->drawString(shown.c_str(), text, VSTGUI::kLeftText);
                if (folder.deletable) {
                    // "xmark" 7 pt medium, 14 x 14 hit box at the right.
                    const VSTGUI::CRect box(row.right - B::kSideMargin - 14.0, row.getCenter().y - 7.0, row.right - B::kSideMargin, row.getCenter().y + 7.0);
                    const VSTGUI::CPoint c = box.getCenter();
                    context->setFrameColor(fg);
                    context->setLineWidth(1.0);
                    context->drawLine(VSTGUI::CPoint(c.x - 2.5, c.y - 2.5), VSTGUI::CPoint(c.x + 2.5, c.y + 2.5));
                    context->drawLine(VSTGUI::CPoint(c.x - 2.5, c.y + 2.5), VSTGUI::CPoint(c.x + 2.5, c.y - 2.5));
                }
                context->setFillColor(T.browserLine);
                context->drawRect(VSTGUI::CRect(row.left, row.bottom - 1.0, row.right, row.bottom), VSTGUI::kDrawFilled);
                if (entry.folder == pressedFolder_ && !folderDragging_) DrawPressTint(context, row);
            }
            context->restoreGlobalState();
        }
        // Parent row
        {
            FileEntry parent;
            parent.name = "..";
            parent.icon = Icon::kParent;
            parent.enabled = model_.canGoToParent;
            if (ButtonLit(PressButton::kParent)) {
                context->setFillColor(Fade(T.browserText, 0.15));
                context->drawRect(B::kParentRow.rect(), VSTGUI::kDrawFilled);
            }
            DrawFileRow(context, B::kParentRow.rect(), parent, /*parent*/ true);
        }
        // File rows
        {
            const VSTGUI::CRect list = B::kFiles.rect();
            context->saveGlobalState();
            context->setClipRect(list);
            if (filesAlpha_ < 1.0) context->setGlobalAlpha((float)filesAlpha_);
            for (std::size_t i = 0; i < model_.files.size(); ++i) {
                const VSTGUI::CRect row = RowRect(list, (int)i, fileScroll_);
                if (row.bottom < list.top || row.top > list.bottom) continue;
                fileCut_[i] = DrawFileRow(context, row, model_.files[i], /*parent*/ false);
                if ((int)i == pressedFile_) DrawPressTint(context, row);
            }
            if (HasFactoryBanner()) {
                const VSTGUI::CRect banner = FactoryBannerRect(list);
                if (banner.bottom >= list.top && banner.top <= list.bottom && factoryBannerBitmap_->getWidth() > 0.0) {
                    const double sx = banner.getWidth() / factoryBannerBitmap_->getWidth();
                    const double sy = banner.getHeight() / factoryBannerBitmap_->getHeight();
                    context->saveGlobalState();
                    context->setBitmapInterpolationQuality(VSTGUI::BitmapInterpolationQuality::kHigh);
                    {
                        VSTGUI::CDrawContext::Transform transform(
                            *context, VSTGUI::CGraphicsTransform().scale(sx, sy).translate(banner.left, banner.top));
                        context->drawBitmap(factoryBannerBitmap_,
                                            VSTGUI::CRect(0.0, 0.0, factoryBannerBitmap_->getWidth(),
                                                          factoryBannerBitmap_->getHeight()));
                    }
                    context->restoreGlobalState();
                    if (ButtonLit(PressButton::kFactoryBanner)) {
                        FillRound(context, FactoryBannerLinkRect(list), 4.0, Fade(T.browserText, 0.14));
                    }
                }
            }
            if (!model_.emptyMessage.empty()) {
                context->setFont(SystemNormal(11.0));
                context->setFontColor(Fade(T.browserText, 0.6));
                context->drawString(model_.emptyMessage.c_str(), RowRect(list, 0, 0.0), VSTGUI::kCenterText);
            }
            context->restoreGlobalState();
        }
    }

    // ---- Mouse ---------------------------------------------------------------

    void onMouseDownEvent(VSTGUI::MouseDownEvent &event) override {
        namespace B = DL::Browser;
        const VSTGUI::CPoint p = event.mousePosition;
        const bool right = event.buttonState.isRight();
        if (tooltips != nullptr) tooltips->dismiss();
        if (!event.buttonState.isLeft() && !right) return;
        // FILES header + footers
        if (!right) {
            if (RefreshZoneRect().pointInside(p)) { BeginButtonPress(PressButton::kRefresh, p); event.consumed = true; return; }
            if (SearchFieldRect().pointInside(p)) {
                event.consumed = true;
                if (onSearchWell) onSearchWell(SearchIconRect().pointInside(p));
                return;
            }
            if (addChip_.pointInside(p)) { event.consumed = true; if (onAddFolder) onAddFolder(); return; }
            if (autoloadChip_.pointInside(p)) { event.consumed = true; if (onToggleAutoload) onToggleAutoload(); return; }
            if (previewChip_.pointInside(p)) { event.consumed = true; if (onTogglePreview) onTogglePreview(); return; }
            if (model_.preview && !levelBar_.isEmpty() && levelBar_.pointInside(p)) {
                event.consumed = true;
                levelDragging_ = true;
                SetLevelFromX(p.x);
                return;
            }
        }
        // Folders
        const VSTGUI::CRect folders = B::kFolders.rect();
        if (folders.pointInside(p)) {
            const int line = RowAt(folders, (int)folderLines_.size(), folderScroll_, p);
            if (line < 0) return;
            event.consumed = true;
            const FolderLine &entry = folderLines_[(std::size_t)line];
            if (entry.folder < 0) {
                // The PACKS title / hint: right-click = the Packs folder.
                if (right && entry.section == 2 && onRowMenu) onRowMenu(-2, -1, p);
                if (!right && entry.hint && entry.section == 3 && onAddFolder) onAddFolder();
                return;
            }
            const int row = entry.folder;
            if (right) { if (onRowMenu) onRowMenu(row, -1, p); return; }
            const VSTGUI::CRect rect = RowRect(folders, line, folderScroll_);
            if (model_.folders[(std::size_t)row].deletable && p.x >= rect.right - B::kSideMargin - 18.0) {
                if (onRemoveFolder) onRemoveFolder(row);
                return;
            }
            if (model_.folders[(std::size_t)row].deletable) {
                // A favourite: a CLICK on release, a re-sort if it travels
                // (the closed hand from the press on).
                pressedFolder_ = row;
                folderDragRow_ = row;
                folderDragging_ = false;
                pressStart_ = p;
                if (onFolderDragCursor) onFolderDragCursor(true);
                invalid();
                return;
            }
            if (onSelectFolder) onSelectFolder(row);
            return;
        }
        // Parent row
        if (B::kParentRow.contains(p.x, p.y)) {
            event.consumed = true;
            if (right) { if (onRowMenu) onRowMenu(-1, -1, p); return; }
            if (model_.canGoToParent) BeginButtonPress(PressButton::kParent, p);
            return;
        }
        // Files
        const VSTGUI::CRect files = B::kFiles.rect();
        if (files.pointInside(p)) {
            const int row = RowAt(files, (int)model_.files.size(), fileScroll_, p);
            if (row < 0) {
                if (!right && !filesBusy_ && HasFactoryBanner() && FactoryBannerLinkRect(files).pointInside(p)) {
                    BeginButtonPress(PressButton::kFactoryBanner, p);
                    event.consumed = true;
                }
                return;
            }
            event.consumed = true;
            if (filesBusy_) return; // the previous folder's rows
            if (right) { if (onRowMenu) onRowMenu(-1, row, p); return; }
            if (!model_.files[(std::size_t)row].enabled) return;
            // A press is a CLICK on release unless it travels (a drag).
            pressedFile_ = row;
            pressStart_ = p;
            pressModifiers_ = (event.modifiers.has(VSTGUI::ModifierKey::Control) ? 1 : 0)
                            | (event.modifiers.has(VSTGUI::ModifierKey::Shift) ? 2 : 0);
            invalid();
            return;
        }
    }

    void onMouseMoveEvent(VSTGUI::MouseMoveEvent &event) override {
        const VSTGUI::CPoint p = event.mousePosition;
        const bool pressing = levelDragging_ || pressedFolder_ >= 0 || pressedFile_ >= 0;
        UpdateTooltip(p, pressing);
        if (!pressing && !filesBusy_ && pressedButton_ == PressButton::kNone && HasFactoryBanner()) {
            const VSTGUI::CRect files = DL::Browser::kFiles.rect();
            SetBannerHover(files.pointInside(p) && FactoryBannerLinkRect(files).pointInside(p));
        } else if (pressedButton_ != PressButton::kFactoryBanner) {
            SetBannerHover(false);
        }
        if (pressedButton_ != PressButton::kNone) {
            event.consumed = true;
            const bool inside = ButtonRect(pressedButton_).pointInside(p);
            if (inside != pressedInside_) { pressedInside_ = inside; invalid(); }
            return;
        }
        if (levelDragging_) {
            event.consumed = true;
            SetLevelFromX(p.x);
            return;
        }
        if (pressedFolder_ >= 0) {
            event.consumed = true;
            if (!folderDragging_ && std::abs(p.y - pressStart_.y) < 3.0) return;
            if (!folderDragging_) invalid(); // the press tint goes
            folderDragging_ = true;
            // The pressed row + the travel in whole rows, kept among the
            // favourites; the editor re-sorts live and hands a new model.
            int first = (int)model_.folders.size();
            for (std::size_t i = 0; i < model_.folders.size(); ++i) {
                if (model_.folders[i].deletable) { first = (int)i; break; }
            }
            const int target = std::clamp(pressedFolder_ + (int)std::lround((p.y - pressStart_.y) / DL::Browser::kRowHeight),
                                          first, (int)model_.folders.size() - 1);
            if (target != folderDragRow_ && onMoveFolder) {
                onMoveFolder(folderDragRow_, target);
                folderDragRow_ = target;
            }
            return;
        }
        if (pressedFile_ < 0) return;
        if (std::hypot(p.x - pressStart_.x, p.y - pressStart_.y) < 4.0) return;
        const int row = pressedFile_;
        pressedFile_ = -1;
        event.consumed = true;
        invalid();
        if (!model_.files[(std::size_t)row].isDirectory && onDragFiles) onDragFiles(row);
    }

    void onMouseUpEvent(VSTGUI::MouseUpEvent &event) override {
        if (pressedButton_ != PressButton::kNone) {
            event.consumed = true;
            const PressButton button = pressedButton_;
            const bool fire = ButtonRect(button).pointInside(event.mousePosition);
            EndButtonPress();
            if (!fire) return;
            if (button == PressButton::kRefresh && onRefresh) onRefresh();
            if (button == PressButton::kParent && model_.canGoToParent && onParent) onParent();
            if (button == PressButton::kFactoryBanner && onFactoryBanner) onFactoryBanner();
            return;
        }
        if (levelDragging_) {
            levelDragging_ = false;
            event.consumed = true;
            return;
        }
        if (pressedFolder_ >= 0) {
            event.consumed = true;
            const int row = pressedFolder_;
            const bool dragged = folderDragging_;
            EndFolderPress();
            if (dragged) {
                if (onMoveFolderEnd) onMoveFolderEnd();
            } else {
                const int line = RowAt(DL::Browser::kFolders.rect(), (int)folderLines_.size(), folderScroll_, event.mousePosition);
                if (line >= 0 && folderLines_[(std::size_t)line].folder == row && onSelectFolder) onSelectFolder(row);
            }
            return;
        }
        if (pressedFile_ < 0) return;
        const int row = pressedFile_;
        pressedFile_ = -1;
        event.consumed = true;
        invalid();
        const VSTGUI::CRect files = DL::Browser::kFiles.rect();
        if (RowAt(files, (int)model_.files.size(), fileScroll_, event.mousePosition) != row) return;
        if (onPickFile) onPickFile(row, pressModifiers_);
    }

    void onMouseCancelEvent(VSTGUI::MouseCancelEvent &event) override {
        event.consumed = pressedFile_ >= 0 || levelDragging_ || pressedFolder_ >= 0 || pressedButton_ != PressButton::kNone;
        EndButtonPress();
        if (pressedFile_ >= 0) invalid();
        pressedFile_ = -1;
        levelDragging_ = false;
        if (pressedFolder_ >= 0) {
            const bool dragged = folderDragging_;
            EndFolderPress();
            if (dragged && onMoveFolderEnd) onMoveFolderEnd(); // the order reached stays
        }
    }

    void onMouseExitEvent(VSTGUI::MouseExitEvent &event) override {
        (void)event;
        SetTooltip({}, {}, {});
        SetBannerHover(false);
    }

    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override {
        namespace B = DL::Browser;
        const VSTGUI::CPoint p = event.mousePosition;
        if (tooltips != nullptr) tooltips->dismiss();
        const double step = WheelNotches(event) * B::kRowHeight * 3.0;
        if (B::kFilesColumn.contains(p.x, p.y)) {
            fileScroll_ = ClampScrollHeight(fileScroll_ - step, B::kFiles.rect(), FilesContentHeight());
            event.consumed = true;
            invalid();
        } else if (B::kFoldersColumn.contains(p.x, p.y)) {
            folderScroll_ = ClampScroll(folderScroll_ - step, B::kFolders.rect(), (int)folderLines_.size());
            event.consumed = true;
            invalid();
        }
    }

private:
    // The FOLDERS column's lines: a section title (`folder` -1; none for
    // FACTORY), a folder row (`folder` = its model index), or an empty
    // FAVOURITES section's hint; an empty PACKS section is skipped.
    // Favourites stay contiguous (the re-sort math counts folder rows).
    struct FolderLine {
        int folder = -1;
        int section = 0;
        bool hint = false;
    };

    void RebuildFolderLines() {
        folderLines_.clear();
        for (int section = 0; section < kSectionCount; ++section) {
            const bool any = std::any_of(model_.folders.begin(), model_.folders.end(),
                                         [section](const FolderEntry &folder) { return folder.section == section; });
            if (section == 2 && !any) continue;
            if (section != 0) folderLines_.push_back({-1, section, false});
            for (std::size_t i = 0; i < model_.folders.size(); ++i) {
                if (model_.folders[i].section == section) folderLines_.push_back({(int)i, section, false});
            }
            if (!any && section == 3) folderLines_.push_back({-1, section, true});
        }
    }

    // The row under the pointer, when its name was drawn cut (`folderCut_` /
    // `fileCut_`, refreshed by draw); nothing while a press is on.
    void UpdateTooltip(const VSTGUI::CPoint &p, bool pressing) {
        namespace B = DL::Browser;
        if (tooltips == nullptr) return;
        if (!pressing && B::kFolders.contains(p.x, p.y)) {
            const int line = RowAt(B::kFolders.rect(), (int)folderLines_.size(), folderScroll_, p);
            const int folder = line >= 0 ? folderLines_[(std::size_t)line].folder : -1;
            if (folder >= 0 && (std::size_t)folder < folderCut_.size() && folderCut_[(std::size_t)folder]) {
                const std::string &name = model_.folders[(std::size_t)folder].name;
                SetTooltip("browser/folder/" + std::to_string(folder) + "/" + name, name, p);
                return;
            }
        } else if (!pressing && !filesBusy_ && B::kFiles.contains(p.x, p.y)) {
            const int row = RowAt(B::kFiles.rect(), (int)model_.files.size(), fileScroll_, p);
            if (row >= 0 && (std::size_t)row < fileCut_.size() && fileCut_[(std::size_t)row]) {
                const std::string &name = model_.files[(std::size_t)row].name;
                SetTooltip("browser/file/" + std::to_string(row) + "/" + name, name, p);
                return;
            }
        }
        SetTooltip({}, {}, p);
    }

    void SetTooltip(const std::string &key, const std::string &text, const VSTGUI::CPoint &p) {
        if (tooltips == nullptr) return;
        if (key == tooltipKey_) {
            tooltips->move(tooltipKey_, p);
            return;
        }
        tooltips->leave(tooltipKey_);
        tooltipKey_ = key;
        tooltips->hover(key, text, p, /*optional*/ false);
    }

    static std::string EllipsizeMiddle(VSTGUI::CDrawContext *context, const std::string &text, double width) {
        if (width <= 0.0 || context->getStringWidth(text.c_str()) <= width) return text;
        // Middle truncation (the mac's `.truncationMode(.middle)`): keep both ends.
        std::size_t keep = text.size();
        while (keep > 2) {
            const std::size_t head = keep / 2, tail = keep - head;
            const std::string candidate = text.substr(0, head) + "\xE2\x80\xA6" + text.substr(text.size() - tail);
            if (context->getStringWidth(candidate.c_str()) <= width) return candidate;
            --keep;
        }
        return "\xE2\x80\xA6";
    }

    // `leading` / `trailing`: room kept for the header's own buttons.
    void DrawHeader(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect, const std::string &title,
                    const std::string &subtitle, double leading = 0.0, double trailing = 0.0) const {
        context->setFont(SystemBold(8.0));
        context->setFontColor(Fade(T.browserText, 0.7));
        VSTGUI::CRect text(rect.left + DL::Browser::kSideMargin + leading, rect.top,
                           rect.right - DL::Browser::kSideMargin - trailing, rect.bottom);
        const double titleW = SpacedStringWidth(context, title, 1.2);
        DrawSpacedStringAligned(context, title, text, 1.2, VSTGUI::kLeftText);
        if (!subtitle.empty()) {
            context->setFont(SystemNormal(8.0));
            context->setFontColor(Fade(T.browserText, 0.5));
            VSTGUI::CRect sub(text.left + titleW + 6.0, rect.top, text.right, rect.bottom);
            // Head truncation: the END of a folder name is what tells folders apart.
            std::string shown = subtitle;
            if (context->getStringWidth(shown.c_str()) > sub.getWidth()) {
                while (shown.size() > 1 && context->getStringWidth(("\xE2\x80\xA6" + shown).c_str()) > sub.getWidth()) shown.erase(0, 1);
                shown = "\xE2\x80\xA6" + shown;
            }
            context->drawString(shown.c_str(), sub, VSTGUI::kLeftText);
        }
        context->setFillColor(T.browserLine);
        context->drawRect(VSTGUI::CRect(rect.left, rect.bottom - 1.0, rect.right, rect.bottom), VSTGUI::kDrawFilled);
    }

    static void DrawLibraryIcon(VSTGUI::CDrawContext *context, const VSTGUI::CRect &box) {
        const VSTGUI::CColor fg = Fade(T.browserText, 0.6);
        auto path = VSTGUI::owned(context->createGraphicsPath());
        if (!path) return;
        for (double dx : {1.0, 3.2, 5.4}) {
            path->beginSubpath(VSTGUI::CPoint(box.left + dx, box.top + 0.5));
            path->addLine(VSTGUI::CPoint(box.left + dx, box.top + 7.5));
        }
        path->beginSubpath(VSTGUI::CPoint(box.left + 7.2, box.top + 0.65));
        path->addLine(VSTGUI::CPoint(box.left + 9.2, box.top + 7.35));
        context->setFrameColor(fg);
        context->setLineWidth(1.1);
        context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathStroked);
    }

    // "arrow.clockwise" 7 pt: an arc open at the top-right, the head at 12
    // o'clock pointing right; LEFT-aligned in `box` like the row icons.
    static void DrawRefreshIcon(VSTGUI::CDrawContext *context, const VSTGUI::CRect &box) {
        const double r = 3.0;
        const VSTGUI::CPoint c(box.left + r + 0.6, box.getCenter().y);
        const VSTGUI::CColor fg = Fade(T.browserText, 0.6);
        auto path = VSTGUI::owned(context->createGraphicsPath());
        if (path) {
            path->addArc(VSTGUI::CRect(c.x - r, c.y - r, c.x + r, c.y + r), -30.0, 265.0, true);
            context->setFrameColor(fg);
            context->setLineWidth(1.2);
            context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathStroked);
        }
        auto head = VSTGUI::owned(context->createGraphicsPath());
        if (head) {
            head->beginSubpath(VSTGUI::CPoint(c.x + 1.8, c.y - r));
            head->addLine(VSTGUI::CPoint(c.x - 0.7, c.y - r - 1.9));
            head->addLine(VSTGUI::CPoint(c.x - 0.7, c.y - r + 1.9));
            head->closeSubpath();
            context->setFillColor(fg);
            context->drawGraphicsPath(head, VSTGUI::CDrawContext::kPathFilled);
        }
    }

    // The search pill (the edit itself is the editor's): very dim, accent
    // while lit; a magnifier, or a clear "xmark.circle.fill" with text.
    void DrawSearchWell(VSTGUI::CDrawContext *context) const {
        const VSTGUI::CRect field = SearchFieldRect();
        FillRound(context, field, DL::Browser::kSearchFieldRadius, model_.searchLit ? T.accent : Fade(T.browserText, 0.05));
        const VSTGUI::CRect icon = SearchIconRect();
        const VSTGUI::CPoint c = icon.getCenter();
        const VSTGUI::CColor fg = model_.searchLit ? T.accentText : T.browserText;
        if (model_.searchHasText) {
            const double r = 4.5;
            context->setFillColor(Fade(fg, 0.9));
            context->drawEllipse(VSTGUI::CRect(c.x - r, c.y - r, c.x + r, c.y + r), VSTGUI::kDrawFilled);
            context->setFrameColor(model_.searchLit ? T.accent : T.browserBg);
            context->setLineWidth(1.1);
            context->drawLine(VSTGUI::CPoint(c.x - 1.8, c.y - 1.8), VSTGUI::CPoint(c.x + 1.8, c.y + 1.8));
            context->drawLine(VSTGUI::CPoint(c.x - 1.8, c.y + 1.8), VSTGUI::CPoint(c.x + 1.8, c.y - 1.8));
            return;
        }
        // The ruler's magnifier, 9 pt.
        const VSTGUI::CPoint g(c.x - 1.0, c.y - 1.0);
        const double r = 3.3, k = 0.70710678;
        context->setFrameColor(Fade(fg, 0.35));
        context->setLineWidth(1.2);
        context->setLineStyle(VSTGUI::CLineStyle(VSTGUI::CLineStyle::kLineCapRound));
        context->drawEllipse(VSTGUI::CRect(g.x - r, g.y - r, g.x + r, g.y + r), VSTGUI::kDrawStroked);
        context->drawLine(VSTGUI::CPoint(g.x + r * k, g.y + r * k), VSTGUI::CPoint(g.x + r * k + 2.9, g.y + r * k + 2.9));
        context->setLineStyle(VSTGUI::kLineSolid);
    }

    // Returns whether the name had to be cut.
    bool DrawFileRow(VSTGUI::CDrawContext *context, const VSTGUI::CRect &row, const FileEntry &file, bool parent) const {
        namespace B = DL::Browser;
        const double alpha = (file.enabled ? 1.0 : 0.45) * (parent ? 0.6 : 1.0);
        if (file.selected) {
            context->setFillColor(T.accent);
            context->drawRect(row, VSTGUI::kDrawFilled);
        }
        const VSTGUI::CColor fg = Fade(file.selected ? T.accentText : T.browserText, alpha);
        const VSTGUI::CRect icon(row.left + B::kSideMargin, row.top, row.left + B::kSideMargin + 16.0, row.bottom);
        DrawIcon(context, icon, file.icon, fg);
        const bool chevron = file.icon == Icon::kFolder;
        if (chevron) {
            // chevron.right 8 pt semibold, at 50 %: a sub-folder opens on the click.
            const double cx = row.right - B::kSideMargin - 2.5, cy = row.getCenter().y;
            context->setFrameColor(Fade(fg, 0.5));
            context->setLineWidth(1.3);
            context->setLineStyle(VSTGUI::CLineStyle(VSTGUI::CLineStyle::kLineCapRound, VSTGUI::CLineStyle::kLineJoinRound));
            context->drawLine(VSTGUI::CPoint(cx - 2.5, cy - 4.0), VSTGUI::CPoint(cx, cy));
            context->drawLine(VSTGUI::CPoint(cx, cy), VSTGUI::CPoint(cx - 2.5, cy + 4.0));
            context->setLineStyle(VSTGUI::kLineSolid);
        }
        context->setFont(SystemNormal(11.0));
        context->setFontColor(fg);
        const VSTGUI::CRect text(icon.right, row.top, row.right - B::kSideMargin - (chevron ? 9.0 : 0.0), row.bottom);
        const std::string shown = EllipsizeMiddle(context, file.name, text.getWidth());
        context->drawString(shown.c_str(), text, VSTGUI::kLeftText);
        context->setFillColor(T.browserLine);
        context->drawRect(VSTGUI::CRect(row.left, row.bottom - 1.0, row.right, row.bottom), VSTGUI::kDrawFilled);
        return shown != file.name;
    }

    // The row icons (SF Symbols at 8 pt, by hand), left-aligned in `box`.
    static void DrawIcon(VSTGUI::CDrawContext *context, const VSTGUI::CRect &box, Icon icon, const VSTGUI::CColor &fg) {
        const double cy = box.getCenter().y;
        const double x = box.left;
        context->setFillColor(fg);
        context->setFrameColor(fg);
        context->setLineWidth(1.0);
        switch (icon) {
            case Icon::kParent:
                context->setFont(SystemSemibold(9.0));
                context->setFontColor(fg);
                context->drawString("\xE2\x86\x90", VSTGUI::CRect(x, box.top, x + 12.0, box.bottom), VSTGUI::kLeftText);
                return;
            case Icon::kFolder: {
                // folder.fill: a tab + body.
                FillRound(context, VSTGUI::CRect(x, cy - 3.0, x + 4.0, cy - 1.0), 0.5, fg);
                FillRound(context, VSTGUI::CRect(x, cy - 2.0, x + 9.0, cy + 3.5), 1.0, fg);
                return;
            }
            case Icon::kCloud: {
                // icloud.slash: a cloud outline with a slash.
                auto path = VSTGUI::owned(context->createGraphicsPath());
                if (path) {
                    path->addEllipse(VSTGUI::CRect(x + 1.0, cy - 1.0, x + 5.0, cy + 3.0));
                    path->addEllipse(VSTGUI::CRect(x + 3.0, cy - 3.5, x + 8.0, cy + 1.5));
                    path->addEllipse(VSTGUI::CRect(x + 6.0, cy - 1.5, x + 10.0, cy + 2.5));
                    context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathStroked);
                }
                context->drawLine(VSTGUI::CPoint(x + 1.0, cy + 4.0), VSTGUI::CPoint(x + 10.0, cy - 4.0));
                return;
            }
            case Icon::kAudio: {
                // `DrumsBrowserWaveIcon`: 7 bars of 1 pt, heights 3 6 9 5 9 6 3.
                static const double kBars[7] = {3, 6, 9, 5, 9, 6, 3};
                const VSTGUI::CColor bar = Fade(fg, 0.7);
                context->setFillColor(bar);
                for (int i = 0; i < 7; ++i) {
                    const double bx = x + i * 2.0;
                    context->drawRect(VSTGUI::CRect(bx, cy - kBars[i] / 2.0, bx + 1.0, cy + kBars[i] / 2.0), VSTGUI::kDrawFilled);
                }
                return;
            }
            case Icon::kPreset: {
                // square.stack.3d.up.fill: three stacked diamonds.
                for (int i = 0; i < 3; ++i) {
                    const double y = cy + 2.5 - i * 2.5;
                    auto path = VSTGUI::owned(context->createGraphicsPath());
                    if (!path) continue;
                    path->beginSubpath(VSTGUI::CPoint(x + 4.5, y - 2.0));
                    path->addLine(VSTGUI::CPoint(x + 9.0, y));
                    path->addLine(VSTGUI::CPoint(x + 4.5, y + 2.0));
                    path->addLine(VSTGUI::CPoint(x, y));
                    path->closeSubpath();
                    context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathFilled);
                }
                return;
            }
            case Icon::kKit: {
                // square.grid.2x2.fill
                for (int r = 0; r < 2; ++r) {
                    for (int c = 0; c < 2; ++c) {
                        FillRound(context, VSTGUI::CRect(x + c * 5.0, cy - 4.5 + r * 5.0, x + c * 5.0 + 4.0, cy - 4.5 + r * 5.0 + 4.0), 0.8, fg);
                    }
                }
                return;
            }
            case Icon::kTrack:
                // square.split.2x1.fill: two halves side by side.
                FillRound(context, VSTGUI::CRect(x, cy - 4.0, x + 3.5, cy + 4.0), 0.8, fg);
                FillRound(context, VSTGUI::CRect(x + 4.5, cy - 4.0, x + 8.0, cy + 4.0), 0.8, fg);
                return;
            case Icon::kPad:
                FillRound(context, VSTGUI::CRect(x, cy - 4.0, x + 8.0, cy + 4.0), 1.0, fg);
                return;
        }
    }

    static VSTGUI::CRect RowRect(const VSTGUI::CRect &list, int index, double scroll) {
        const double top = list.top + index * DL::Browser::kRowHeight - scroll;
        return VSTGUI::CRect(list.left, top, list.right, top + DL::Browser::kRowHeight);
    }
    static double ClampScrollHeight(double scroll, const VSTGUI::CRect &list, double contentHeight) {
        const double maximum = std::max(0.0, contentHeight - list.getHeight());
        return std::clamp(scroll, 0.0, maximum);
    }
    static double ClampScroll(double scroll, const VSTGUI::CRect &list, int count) {
        return ClampScrollHeight(scroll, list, count * DL::Browser::kRowHeight);
    }
    bool HasFactoryBanner() const { return model_.showFactoryBanner && factoryBannerBitmap_ != nullptr; }
    double FilesContentHeight() const {
        namespace B = DL::Browser;
        double h = (double)model_.files.size() * B::kRowHeight;
        if (HasFactoryBanner()) h += B::kFactoryBannerTopMargin + B::kFactoryBannerHeight + B::kFactoryBannerBottomMargin;
        return h;
    }
    VSTGUI::CRect FactoryBannerRect(const VSTGUI::CRect &list) const {
        namespace B = DL::Browser;
        const double x = list.left + (list.getWidth() - B::kFactoryBannerWidth) / 2.0;
        const double top = list.top + (double)model_.files.size() * B::kRowHeight + B::kFactoryBannerTopMargin - fileScroll_;
        return VSTGUI::CRect(x, top, x + B::kFactoryBannerWidth, top + B::kFactoryBannerHeight);
    }
    VSTGUI::CRect FactoryBannerLinkRect(const VSTGUI::CRect &list) const {
        const VSTGUI::CRect banner = FactoryBannerRect(list);
        return VSTGUI::CRect(banner.left + 13.0, banner.top + 100.0, banner.left + 173.0, banner.top + 120.0);
    }
    void SetBannerHover(bool hovering) {
        if (hovering == bannerHover_) return;
        bannerHover_ = hovering;
        if (onBannerHoverCursor) onBannerHoverCursor(hovering);
    }
    static int RowAt(const VSTGUI::CRect &list, int count, double scroll, const VSTGUI::CPoint &where) {
        if (!list.pointInside(where)) return -1;
        const int index = (int)std::floor((where.y - list.top + scroll) / DL::Browser::kRowHeight);
        return index >= 0 && index < count ? index : -1;
    }
    void SetLevelFromX(double x) {
        if (levelBar_.isEmpty()) return;
        const int level = (int)std::lround(std::clamp((x - levelBar_.left) / levelBar_.getWidth(), 0.0, 1.0) * 100.0);
        if (onMonitorLevel) onMonitorLevel(level);
    }

    Model model_;
    std::vector<FolderLine> folderLines_;
    // Per model folder / file: its name was drawn cut (last draw).
    std::vector<bool> folderCut_, fileCut_;
    std::string tooltipKey_;
    bool filesBusy_ = false;
    double filesAlpha_ = 1.0;
    double folderScroll_ = 0.0;
    double fileScroll_ = 0.0;
    VSTGUI::CRect addChip_, autoloadChip_, previewChip_, levelBar_;
    void EndFolderPress() {
        pressedFolder_ = folderDragRow_ = -1;
        folderDragging_ = false;
        if (onFolderDragCursor) onFolderDragCursor(false);
        invalid();
    }

    // A FILES row / favourite held by a press (mac `DrumsBrowserPressTint`,
    // over the row: a selected row shows it too) until the release.
    void DrawPressTint(VSTGUI::CDrawContext *context, const VSTGUI::CRect &row) const {
        FillRound(context, row, 2.0, Fade(T.browserText, 0.15));
    }

    // The refresh button / parent row (mac `DrumsBrowserPressStyle`): tinted
    // while pressed and the pointer inside, the action on release inside.
    enum class PressButton { kNone, kRefresh, kParent, kFactoryBanner };
    PressButton pressedButton_ = PressButton::kNone;
    bool pressedInside_ = false;
    bool bannerHover_ = false;
    VSTGUI::SharedPointer<VSTGUI::CBitmap> factoryBannerBitmap_;
    // The refresh icon + the FILES title: ONE button (mac `header`).
    VSTGUI::CRect RefreshZoneRect() const {
        VSTGUI::CRect zone = RefreshRect();
        zone.right += filesTitleWidth_;
        return zone;
    }
    double filesTitleWidth_ = 30.0; // measured at each draw
    VSTGUI::CRect ButtonRect(PressButton button) const {
        if (button == PressButton::kRefresh) return RefreshZoneRect();
        if (button == PressButton::kFactoryBanner) {
            const VSTGUI::CRect list = DL::Browser::kFiles.rect();
            VSTGUI::CRect r = FactoryBannerLinkRect(list);
            r.top = std::max(r.top, list.top);
            r.bottom = std::min(r.bottom, list.bottom);
            return r;
        }
        return DL::Browser::kParentRow.rect();
    }
    bool ButtonLit(PressButton button) const { return pressedButton_ == button && pressedInside_; }
    void BeginButtonPress(PressButton button, const VSTGUI::CPoint &p) {
        pressedButton_ = button;
        pressedInside_ = ButtonRect(button).pointInside(p);
        invalid();
    }
    void EndButtonPress() {
        if (pressedButton_ == PressButton::kNone) return;
        pressedButton_ = PressButton::kNone;
        pressedInside_ = false;
        invalid();
    }

    int pressedFile_ = -1;
    int pressModifiers_ = 0;
    VSTGUI::CPoint pressStart_;
    bool levelDragging_ = false;
    // A favourite FOLDERS row pressed (its row at the press), the row it
    // sits on now while dragged.
    int pressedFolder_ = -1;
    int folderDragRow_ = -1;
    bool folderDragging_ = false;
};

} // namespace winui
} // namespace vst3
} // namespace oxo
