#include "EraseHandler.h"

#include <algorithm>
#include <cmath>

#include <memory>   // for make_unique, unique_ptr
#include <utility>  // for move
#include <vector>   // for vector

#include <gdk/gdk.h>  // for GdkRectangle
#include <glib.h>     // for gint

#include "control/ToolEnums.h"            // for ERASER_TYPE_DELETE_STROKE
#include "control/ToolHandler.h"          // for ToolHandler
#include "gui/LegacyRedrawable.h"         // for Redrawable
#include "model/Document.h"               // for Document
#include "model/Element.h"                // for Element, ELEMENT_STROKE
#include "model/Layer.h"                  // for Layer
#include "model/Stroke.h"                 // for Stroke
#include "model/XojPage.h"                // for XojPage
#include "model/eraser/ErasableStroke.h"  // for ErasableStroke
#include "model/eraser/PaddedBox.h"       // for PaddedBox
#include "undo/DeleteUndoAction.h"        // for DeleteUndoAction
#include "undo/EraseUndoAction.h"         // for EraseUndoAction
#include "undo/UndoRedoHandler.h"         // for UndoRedoHandler
#include "util/Range.h"                   // for Range
#include "util/SmallVector.h"             // for SmallVector

EraseHandler::EraseHandler(UndoRedoHandler* undo, Document* doc, const PageRef& page, ToolHandler* handler,
                           LegacyRedrawable* view):
        page(page),
        handler(handler),
        view(view),
        doc(doc),
        undo(undo),
        eraseDeleteUndoAction(nullptr),
        eraseUndoAction(nullptr),
        halfEraserSize(0) {}

EraseHandler::~EraseHandler() {
    if (this->eraseDeleteUndoAction) {
        this->finalize();
    }
}

/**
 * Handle eraser event: "Delete Stroke" and "Standard", Whiteout is not handled here
 */
void EraseHandler::erase(double x, double y) {
    this->halfEraserSize = this->handler->getThickness();

    Range range(x, y);

    Layer* l = page->getSelectedLayer();

    // INK_MASTER: in "delete stroke" mode, also check the points between the previous and the current
    // eraser position. Otherwise a fast eraser movement jumps over strokes and only some get deleted.
    if (this->handler->getEraserType() == ERASER_TYPE_DELETE_STROKE && this->hasLastPos) {
        double dx = x - this->lastX;
        double dy = y - this->lastY;
        double dist = std::hypot(dx, dy);
        double step = std::max(0.5, this->halfEraserSize);
        int n = static_cast<int>(dist / step);
        for (int i = 1; i <= n && i < 400; i++) {
            double t = static_cast<double>(i) / (n + 1);
            eraseAt(l, this->lastX + dx * t, this->lastY + dy * t, range);
        }
    }
    eraseAt(l, x, y, range);

    this->lastX = x;
    this->lastY = y;
    this->hasLastPos = true;

    this->view->rerenderRange(range);
}

void EraseHandler::eraseAt(Layer* l, double x, double y, Range& range) {
    GdkRectangle eraserRect = {gint(x - halfEraserSize), gint(y - halfEraserSize), gint(halfEraserSize * 2) + 1,
                               gint(halfEraserSize * 2) + 1};
    range.addPoint(x - halfEraserSize, y - halfEraserSize);
    range.addPoint(x + halfEraserSize, y + halfEraserSize);

    for (Element* e: xoj::refElementContainer(l->getElements())) {
        if (e->getType() == ELEMENT_STROKE && e->intersectsArea(&eraserRect)) {
            eraseStroke(l, dynamic_cast<Stroke*>(e), x, y, range);
        }
    }
}

void EraseHandler::eraseStroke(Layer* l, Stroke* s, double x, double y, Range& range) {
    ErasableStroke* erasable = s->getErasable();
    if (!erasable) {
        if (this->handler->getEraserType() == ERASER_TYPE_DELETE_STROKE) {
            if (!s->intersects(x, y, halfEraserSize)) {
                // The stroke does not intersect the eraser square
                return;
            }

            // delete the entire stroke
            this->doc->lock();
            auto [stroke, pos] = l->removeElement(s);
            this->doc->unlock();

            if (pos == -1) {
                return;
            }
            range.addPoint(s->getX(), s->getY());
            range.addPoint(s->getX() + s->getElementWidth(), s->getY() + s->getElementHeight());

            // removed the if statement - this prevents us from putting multiple elements into a
            // stroke erase operation, but it also prevents the crashing and layer issues!
            if (!this->eraseDeleteUndoAction) {
                auto eraseDel = std::make_unique<DeleteUndoAction>(this->page, true);
                // Todo check dangerous: this->eraseDeleteUndoAction could be a dangling reference
                this->eraseDeleteUndoAction = eraseDel.get();
                this->undo->addUndoAction(std::move(eraseDel));
            }

            this->eraseDeleteUndoAction->addElement(l, std::move(stroke), pos);
        } else {  // Default eraser
            auto pos = l->indexOf(s);
            if (pos == -1) {
                return;
            }

            const double paddingCoeff = PADDING_COEFFICIENT_CAP[s->getStrokeCapStyle()];
            const PaddedBox paddedEraserBox{{x, y}, halfEraserSize, halfEraserSize + paddingCoeff * s->getWidth()};
            auto intersectionParameters = s->intersectWithPaddedBox(paddedEraserBox);

            if (intersectionParameters.empty()) {
                // The stroke does not intersect the eraser square
                return;
            }

            if (this->eraseUndoAction == nullptr) {
                auto eraseUndo = std::make_unique<EraseUndoAction>(this->page);
                // Todo check dangerous: this->eraseDeleteUndoAction could be a dangling reference
                this->eraseUndoAction = eraseUndo.get();
                this->undo->addUndoAction(std::move(eraseUndo));
            }

            doc->lock();
            erasable = new ErasableStroke(*s);
            s->setErasable(erasable);
            doc->unlock();
            this->eraseUndoAction->addOriginal(l, s, pos);
            erasable->beginErasure(intersectionParameters, range);
        }
    } else {
        /**
         * This stroke has already been touched by the eraser
         * (Necessarily the default eraser)
         */
        auto pos = l->indexOf(s);
        if (pos == -1) {
            return;
        }
        const double paddingCoeff = PADDING_COEFFICIENT_CAP[s->getStrokeCapStyle()];
        const PaddedBox paddedEraserBox{{x, y}, halfEraserSize, halfEraserSize + paddingCoeff * s->getWidth()};
        erasable->erase(paddedEraserBox, range);
    }
}

void EraseHandler::finalize() {
    this->hasLastPos = false;
    if (this->eraseUndoAction) {
        this->eraseUndoAction->finalize();
        this->eraseUndoAction = nullptr;
    } else if (this->eraseDeleteUndoAction) {
        this->eraseDeleteUndoAction = nullptr;
    }
}
