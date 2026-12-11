/*
 * Xournal++ (INK_MASTER)
 *
 * Pen menu panel for the floating toolbox / toolbars:
 * tool name, thickness slider, live stroke preview and a pressure-sensitivity switch.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string

#include <gtk/gtk.h>  // for GtkWidget

#include "AbstractToolItem.h"  // for AbstractToolItem

class Control;

class PenPanelToolItem: public AbstractToolItem {
public:
    PenPanelToolItem(std::string id, Control* control, std::string iconName);
    ~PenPanelToolItem() override = default;

    xoj::util::WidgetSPtr createItem(bool horizontal) override;
    std::string getToolDisplayName() const override;
    GtkWidget* getNewToolIcon() const override;

private:
    Control* control;
    std::string iconName;
};
