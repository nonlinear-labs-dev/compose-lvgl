#pragma once
#include "CustomDrawingElement.h"
#include "DrawContext.h"

#include <compose/state/LabelData.h>
#include "LabelShared.h"
#include "compose/FreeTypeFont.h"
#include <functional>
#include <string>
#include <utility>

namespace Compose
{
  class Label : public Widget
  {
   public:
    using Widget::setModifier;
    using WidgetType = Widget::WidgetType;

    using AutorunStringCB = std::function<std::string()>;

    template <typename... tArgs>
    explicit Label(BaseWidget &parent, tArgs &&...args)
        : Widget(lv_canvas_create(parent.getHandle()))
    {
      setLabelRenderingFunction();
      setModifier(Text { "" });
      applyDefaultStyle(BaseWidget::getHandle());
      Label::setModifier(BackgroundColor { Color::TRANSPARENT() });
      Label::setModifier(PrimaryColor { Color::WHITE() });
      setModifier(VerticalAlign::CENTER());
      setModifier(TextAlign::CENTER());

      if(lv_obj_get_style_width(parent.getHandle(), LV_PART_MAIN) == LV_SIZE_CONTENT)
        Label::setModifier(Width::FIT_CONTENT());
      else
        Label::setModifier(Width::FULL());

      if(lv_obj_get_style_height(parent.getHandle(), LV_PART_MAIN) == LV_SIZE_CONTENT)
        Label::setModifier(Height::FIT_CONTENT());
      else
        Label::setModifier(Height::FULL());

      doAutorun(
          [handle = getHandle()]
          {
            const Label l(handle);
            const auto &labelData = l.getDataForKey<LabelData>(c_labelData);
            const auto [width] = labelData.width.get();
            const auto [height] = labelData.height.get();

            const auto &fontDesc = labelData.font.get();
            const auto &font = s_fontStorage->getFont(fontDesc);
            const auto text = labelData.text.get();

            if(width == LV_SIZE_CONTENT)
            {
              const auto textWidth = font.getStringWidth(text.text) + LabelShared::cursorSpace(labelData.cursor.get());
              lv_obj_set_width(handle, textWidth);
            }

            if(height == LV_SIZE_CONTENT)
            {
              const auto textHeight = font.getFontHeight();
              lv_obj_set_height(handle, textHeight);
            }
          });
      setModifiers(this, parent, std::forward<tArgs>(args)...);
    }

    explicit Label(WidgetType *w)
        : Widget(w)
    {
    }

    void setModifier(Width w) const override;
    void setModifier(Height h) const override;

    void operator<<(AutorunStringCB &&cb) const;

    void setModifier(Text s) const;
    void setModifier(Cursor c) const;
    void setModifier(TextAlign a) const override;
    void setModifier(VerticalAlign v) const override;

    void setModifier(PrimaryColor s) const override;
    void setModifier(BackgroundColor c) const override;
    void setModifier(Font s) const override;

   private:
    void setLabelRenderingFunction() const;
    void setDrawCall(CustomDrawingElement::tDrawCB &&draw) const;
  };
}

#define LABEL(...) it.add(Compose::Label(it __VA_OPT__(, __VA_ARGS__))) << [=](Compose::Label &&it)
#define USE_FONT_STORAGE(...) Compose::s_fontStorage = std::make_unique<Compose::FontStorage>(__VA_ARGS__);
