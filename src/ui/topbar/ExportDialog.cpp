#include "ui/topbar/ExportDialog.h"

#include "ui/Overlay.h"
#include "ui/topbar/ExportView.h"

#include <memory>
#include <utility>
#include <vector>

namespace bitlody::ui {

void showExportDialog(UiContext& ui, ExportPage page, ExportSystem system) {
    if (ui.overlay == nullptr || ui.overlay->isModal()) return;
    Control::finishTyping(ui);                           // what is being typed into the song belongs into the file
    auto view = std::make_unique<topbar::ExportView>(ui, page, std::move(system));
    std::vector<DialogButton> buttons;
    buttons.push_back({ui.tr("Close", "关闭"), DialogButton::Role::cancel, [v = view.get()] { v->leave(); }});
    ui.overlay->showDialog(ui.tr("Export", "导出"), std::move(view), std::move(buttons));
}

}  // namespace bitlody::ui
