#include "LVGLFixture.h"
#include "compose/widgets/Widget.h"
#include "compose/widgets/handler/DragDrop.h"
#include "TestFinger.h"

#include <catch2/catch_all.hpp>

namespace
{
  constexpr auto c_type = "preset";
  constexpr auto c_key = "DragDropSource_preset";
  constexpr auto c_payloadKey = "uuid";
  constexpr auto c_longerThanLongPressMS = 1000;

  using SourceData = Compose::DragDrop::DragDropForContent::Source::Data;

  void bindDragSource(Compose::Widget &widget, const std::string &payload)
  {
    widget.dragDrop(c_type) << [payload](Compose::DragDrop::DragDropForContent *it)
    { (*it->source) << [payload] { return nlohmann::json { { c_payloadKey, payload } }; }; };
  }

  void bindLongPressDragSource(Compose::Widget &widget)
  {
    widget.dragDrop(c_type, Compose::DragDrop::DragDropForContent::Source::StartingCondition::LONG_PRESS())
        << [](Compose::DragDrop::DragDropForContent *it)
    { (*it->source) << [] { return nlohmann::json { { c_payloadKey, "dragged" } }; }; };
  }

  void holdLongerThanLongPress(TestFinger &finger, const lv_point_t point)
  {
    lv_tick_inc(c_longerThanLongPressMS);
    finger.moveTo(point);
  }

  std::string draggedPayloadOf(const Compose::Widget &widget)
  {
    auto *data = widget.getData<SourceData>(c_key);
    REQUIRE(data != nullptr);

    const auto content = data->m_getter();
    REQUIRE(content.has_value());

    return content->at(c_payloadKey).get<std::string>();
  }

  void bindDropTarget(Compose::Widget &widget)
  {
    widget.dragDrop(c_type) << [](Compose::DragDrop::DragDropForContent *it)
    { (*it->target) << [](const nlohmann::json &) { }; };
  }

  lv_obj_t *setArea(lv_obj_t *obj, const lv_area_t &area)
  {
    lv_obj_set_pos(obj, area.x1, area.y1);
    lv_obj_set_size(obj, lv_area_get_width(&area), lv_area_get_height(&area));
    return obj;
  }

  lv_obj_t *placeAt(lv_obj_t *parent, const lv_area_t &area)
  {
    return setArea(lv_obj_create(parent), area);
  }

  lv_obj_t *placeUnstyledAt(lv_obj_t *parent, const lv_area_t &area)
  {
    auto *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    return setArea(obj, area);
  }

  void countClicks(Compose::Widget &widget, int &clicks)
  {
    widget.clicked << [&clicks](Compose::Position)
    {
      ++clicks;
      return true;
    };
  }
}

TEST_CASE_METHOD(Compose::Test::LVGLFixture, "Rebinding a drag source replaces its payload", "[DragDrop]")
{
  Compose::Widget widget(lv_obj_create(m_root));

  bindDragSource(widget, "first");
  CHECK(draggedPayloadOf(widget) == "first");

  bindDragSource(widget, "second");
  CHECK(draggedPayloadOf(widget) == "second");
}

TEST_CASE_METHOD(Compose::Test::LVGLFixture, "Content scrolled out of its container does not hide a drop target", "[DragDrop]")
{
  lv_screen_load(m_root);

  Compose::Widget target(placeAt(m_root, { .x1 = 0, .y1 = 0, .x2 = 799, .y2 = 99 }));
  auto *scroller = placeAt(m_root, { .x1 = 0, .y1 = 200, .x2 = 799, .y2 = 399 });
  placeAt(scroller, { .x1 = 0, .y1 = 0, .x2 = 799, .y2 = 1999 });
  Compose::Widget source(placeAt(m_root, { .x1 = 0, .y1 = 420, .x2 = 199, .y2 = 469 }));

  bindDropTarget(target);
  bindDragSource(source, "dragged");

  lv_obj_update_layout(m_root);
  lv_obj_scroll_to_y(scroller, 1000, LV_ANIM_OFF);

  TestFinger finger;
  finger.pressAt({ .x = 100, .y = 445 });
  finger.moveTo({ .x = 100, .y = 50 });

  CHECK(target.isCurrentDropTarget());
}

TEST_CASE_METHOD(Compose::Test::LVGLFixture, "A drop target overflowing a parent with visible overflow stays reachable", "[DragDrop]")
{
  lv_screen_load(m_root);

  auto *parent = placeUnstyledAt(m_root, { .x1 = 100, .y1 = 100, .x2 = 299, .y2 = 199 });
  lv_obj_add_flag(parent, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
  Compose::Widget target(placeUnstyledAt(parent, { .x1 = 150, .y1 = 50, .x2 = 249, .y2 = 149 }));
  Compose::Widget source(placeAt(m_root, { .x1 = 0, .y1 = 420, .x2 = 199, .y2 = 469 }));

  bindDropTarget(target);
  bindDragSource(source, "dragged");
  lv_obj_update_layout(m_root);

  TestFinger finger;
  finger.pressAt({ .x = 100, .y = 445 });
  finger.moveTo({ .x = 320, .y = 230 });

  CHECK(target.isCurrentDropTarget());
}

TEST_CASE_METHOD(Compose::Test::LVGLFixture, "Releasing a dragged source does not click it", "[DragDrop]")
{
  lv_screen_load(m_root);

  Compose::Widget source(placeAt(m_root, { .x1 = 0, .y1 = 420, .x2 = 199, .y2 = 469 }));
  bindDragSource(source, "dragged");
  auto clicks = 0;
  countClicks(source, clicks);
  lv_obj_update_layout(m_root);

  TestFinger finger;
  finger.pressAt({ .x = 100, .y = 445 });
  finger.moveTo({ .x = 100, .y = 300 });
  REQUIRE(Compose::DragDropContext::get().isDragging());
  finger.release();

  CHECK_FALSE(Compose::DragDropContext::get().isDragging());
  CHECK(clicks == 0);
}

TEST_CASE_METHOD(Compose::Test::LVGLFixture, "Releasing a drag source that was not dragged clicks it", "[DragDrop]")
{
  lv_screen_load(m_root);

  Compose::Widget source(placeAt(m_root, { .x1 = 0, .y1 = 420, .x2 = 199, .y2 = 469 }));
  bindDragSource(source, "dragged");
  auto clicks = 0;
  countClicks(source, clicks);
  lv_obj_update_layout(m_root);

  TestFinger finger;
  finger.pressAt({ .x = 100, .y = 445 });
  finger.release();

  CHECK(clicks == 1);
}

TEST_CASE_METHOD(Compose::Test::LVGLFixture, "A long press only source does not drag before the long press", "[DragDrop]")
{
  lv_screen_load(m_root);

  Compose::Widget source(placeAt(m_root, { .x1 = 0, .y1 = 420, .x2 = 199, .y2 = 469 }));
  bindLongPressDragSource(source);
  lv_obj_update_layout(m_root);

  TestFinger finger;
  finger.pressAt({ .x = 100, .y = 445 });
  finger.moveTo({ .x = 100, .y = 300 });

  CHECK_FALSE(Compose::DragDropContext::get().isDragging());
  finger.release();
}

TEST_CASE_METHOD(Compose::Test::LVGLFixture, "A long press only source drags after the long press", "[DragDrop]")
{
  lv_screen_load(m_root);

  Compose::Widget source(placeAt(m_root, { .x1 = 0, .y1 = 420, .x2 = 199, .y2 = 469 }));
  bindLongPressDragSource(source);
  lv_obj_update_layout(m_root);

  TestFinger finger;
  finger.pressAt({ .x = 100, .y = 445 });
  holdLongerThanLongPress(finger, { .x = 100, .y = 445 });
  finger.moveTo({ .x = 100, .y = 300 });

  CHECK(Compose::DragDropContext::get().isDragging());
  finger.release();
}
