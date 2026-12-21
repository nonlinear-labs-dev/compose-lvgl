#include "LVGLFixture.h"
#include "compose/widgets/container/List.h"
#include "src/core/lv_obj_draw_private.h"

#include <catch2/catch_all.hpp>
#include <reactive/Var.h>
#include <vector>

using Compose::Test::LVGLFixture;

namespace
{
  struct ItemAutoruns
  {
    Reactive::Var<int> observed { 0 };
    std::vector<size_t> ranFor;

    Compose::BasicItemBuilder<size_t> builder()
    {
      return [this](Compose::Widget &it, const size_t &item)
      {
        it.doAutorun(
            [this, item]
            {
              observed.get();
              ranFor.push_back(item);
            });
      };
    }

    std::vector<size_t> runsAfterChange()
    {
      ranFor.clear();
      observed = observed.peek() + 1;
      return ranFor;
    }
  };
}

TEST_CASE_METHOD(LVGLFixture, "A reused list item container only runs the autoruns of its current item", "[List]")
{
  ItemAutoruns autoruns;
  Compose::Widget root(m_root);
  Compose::BasicListItemContainer<size_t> container(root, Compose::Axis::Vertical);

  container.setChildId(autoruns.builder(), 1);
  container.setChildId(autoruns.builder(), 2);

  CHECK(autoruns.runsAfterChange() == std::vector<size_t> { 2 });

  lv_obj_delete(container.getHandle());
}

TEST_CASE_METHOD(LVGLFixture, "A list item container leaves room for what its item draws beyond itself", "[List]")
{
  constexpr int growth = 2;
  Compose::Widget root(m_root);
  Compose::BasicListItemContainer<size_t> container(root, Compose::Axis::Vertical);

  container.setChildId([](Compose::Widget &it, const size_t &) { it.setModifier(Compose::TransformSize { .width = growth, .height = growth }); },
                       1);

  CHECK(lv_obj_has_flag(container.getHandle(), LV_OBJ_FLAG_OVERFLOW_VISIBLE));
  CHECK(lv_obj_get_ext_draw_size(container.getHandle()) == growth);
}

namespace
{
  constexpr int c_itemHeight = 48;
  constexpr size_t c_itemCount = 20;
  constexpr size_t c_scrollTarget = 8;

  void buildListScrolledTo(Compose::Widget &it, Reactive::Var<int> *listHeight, const bool revealVisibleTargetOnResize)
  {
    using namespace Compose;

    LIST_BY_INDEX(Axis::Vertical, Width::FULL())
    {
      HEIGHT(listHeight->get());

      LIST_SIZE()
      {
        return c_itemCount;
      };

      LIST_ITEM_BY_INDEX(Widget & it, size_t)
      {
        FIXED_SIZE({ 100, c_itemHeight });
      };

      LIST_SCROLL_TO()
      {
        return c_scrollTarget;
      };

      if(revealVisibleTargetOnResize)
      {
        ON_SIZE_CHANGED(const auto &resize)
        {
          if(resize.wasVisible(c_scrollTarget))
            resize.reveal(c_scrollTarget);
        };
      }
    };
  }
}

TEST_CASE_METHOD(LVGLFixture, "A size changed handler can reveal a target that was visible before", "[List]")
{
  Reactive::Var<int> listHeight { 10 * c_itemHeight };
  Compose::Widget root(m_root);
  buildListScrolledTo(root, &listHeight, true);
  auto *list = lv_obj_get_child(m_root, 0);
  lv_obj_update_layout(m_root);
  REQUIRE(lv_obj_get_scroll_top(list) == 0);

  listHeight = 7 * c_itemHeight;
  lv_obj_update_layout(m_root);

  CHECK(lv_obj_get_scroll_top(list) == static_cast<int>(c_scrollTarget + 1 - 7) * c_itemHeight);

  lv_obj_delete(list);
}

TEST_CASE_METHOD(LVGLFixture, "Revealing a target that stays visible keeps the scroll position", "[List]")
{
  Reactive::Var<int> listHeight { 10 * c_itemHeight };
  Compose::Widget root(m_root);
  buildListScrolledTo(root, &listHeight, true);
  auto *list = lv_obj_get_child(m_root, 0);
  lv_obj_update_layout(m_root);

  listHeight = 9 * c_itemHeight;
  lv_obj_update_layout(m_root);

  CHECK(lv_obj_get_scroll_top(list) == 0);

  lv_obj_delete(list);
}

TEST_CASE_METHOD(LVGLFixture, "A target scrolled out of view was not visible before the resize", "[List]")
{
  Reactive::Var<int> listHeight { 10 * c_itemHeight };
  Compose::Widget root(m_root);
  buildListScrolledTo(root, &listHeight, true);
  auto *list = lv_obj_get_child(m_root, 0);
  lv_obj_update_layout(m_root);
  lv_obj_scroll_to_y(list, 10 * c_itemHeight, LV_ANIM_OFF);

  listHeight = 7 * c_itemHeight;
  lv_obj_update_layout(m_root);

  CHECK(lv_obj_get_scroll_top(list) == 10 * c_itemHeight);

  lv_obj_delete(list);
}

TEST_CASE_METHOD(LVGLFixture, "A target scrolled back into view was visible before the resize", "[List]")
{
  Reactive::Var<int> listHeight { 10 * c_itemHeight };
  Compose::Widget root(m_root);
  buildListScrolledTo(root, &listHeight, true);
  auto *list = lv_obj_get_child(m_root, 0);
  lv_obj_update_layout(m_root);
  lv_obj_scroll_to_y(list, 10 * c_itemHeight, LV_ANIM_OFF);
  lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);

  listHeight = 7 * c_itemHeight;
  lv_obj_update_layout(m_root);

  CHECK(lv_obj_get_scroll_top(list) == static_cast<int>(c_scrollTarget + 1 - 7) * c_itemHeight);

  lv_obj_delete(list);
}

TEST_CASE_METHOD(LVGLFixture, "A shrinking list without size changed handler keeps its scroll position", "[List]")
{
  Reactive::Var<int> listHeight { 10 * c_itemHeight };
  Compose::Widget root(m_root);
  buildListScrolledTo(root, &listHeight, false);
  auto *list = lv_obj_get_child(m_root, 0);
  lv_obj_update_layout(m_root);

  listHeight = 7 * c_itemHeight;
  lv_obj_update_layout(m_root);

  CHECK(lv_obj_get_scroll_top(list) == 0);

  lv_obj_delete(list);
}

namespace
{
  constexpr size_t c_lastItem = c_itemCount - 1;
  constexpr int c_visibleItems = 7;

  void buildListScrollingBeforeItsItems(Compose::Widget &it)
  {
    using namespace Compose;

    LIST_BY_INDEX(Axis::Vertical, Width::FULL())
    {
      HEIGHT(c_visibleItems * c_itemHeight);

      LIST_SCROLL_TO()
      {
        return c_lastItem;
      };

      LIST_ITEM_BY_INDEX(Widget & it, size_t)
      {
        FIXED_SIZE({ 100, c_itemHeight });
      };

      LIST_SIZE()
      {
        return c_itemCount;
      };
    };
  }
}

TEST_CASE_METHOD(LVGLFixture, "A list scrolls to its target whatever the order of its declarations", "[List]")
{
  Compose::Widget root(m_root);
  buildListScrollingBeforeItsItems(root);
  auto *list = lv_obj_get_child(m_root, 0);
  lv_obj_update_layout(m_root);

  CHECK(lv_obj_get_scroll_top(list) == static_cast<int>(c_lastItem + 1 - c_visibleItems) * c_itemHeight);

  lv_obj_delete(list);
}

namespace
{
  struct GrowingList
  {
    Reactive::Var<size_t> size { 9 };
    Reactive::Var<size_t> target { 0 };
  };

  void buildGrowingList(Compose::Widget &it, GrowingList *growing)
  {
    using namespace Compose;

    LIST_BY_INDEX(Axis::Vertical, Width::FULL())
    {
      HEIGHT(c_visibleItems * c_itemHeight);

      LIST_SIZE()
      {
        return growing->size.get();
      };

      LIST_ITEM_BY_INDEX(Widget & it, size_t)
      {
        FIXED_SIZE({ 100, c_itemHeight });
      };

      LIST_SCROLL_TO()
      {
        return growing->target.get();
      };
    };
  }

  constexpr size_t c_targetBeyondFirstModel = 18;
  constexpr int c_scrollTopShowingTarget = static_cast<int>(c_targetBeyondFirstModel + 1 - c_visibleItems) * c_itemHeight;
}

TEST_CASE_METHOD(LVGLFixture, "A list scrolls to a target that arrives before the rows that contain it", "[List]")
{
  GrowingList growing;
  Compose::Widget root(m_root);
  buildGrowingList(root, &growing);
  auto *list = lv_obj_get_child(m_root, 0);
  lv_obj_update_layout(m_root);

  growing.target = c_targetBeyondFirstModel;
  growing.size = c_itemCount;
  lv_obj_update_layout(m_root);

  CHECK(lv_obj_get_scroll_top(list) == c_scrollTopShowingTarget);

  lv_obj_delete(list);
}

TEST_CASE_METHOD(LVGLFixture, "A list scrolls to a target that arrives after the rows that contain it", "[List]")
{
  GrowingList growing;
  Compose::Widget root(m_root);
  buildGrowingList(root, &growing);
  auto *list = lv_obj_get_child(m_root, 0);
  lv_obj_update_layout(m_root);

  growing.size = c_itemCount;
  growing.target = c_targetBeyondFirstModel;
  lv_obj_update_layout(m_root);

  CHECK(lv_obj_get_scroll_top(list) == c_scrollTopShowingTarget);

  lv_obj_delete(list);
}

TEST_CASE_METHOD(LVGLFixture, "A reached target does not pull the list back when its rows change later", "[List]")
{
  GrowingList growing;
  growing.size = c_itemCount;
  Compose::Widget root(m_root);
  buildGrowingList(root, &growing);
  auto *list = lv_obj_get_child(m_root, 0);
  lv_obj_update_layout(m_root);
  growing.target = c_targetBeyondFirstModel;
  lv_obj_update_layout(m_root);

  lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
  growing.size = c_itemCount + 1;
  lv_obj_update_layout(m_root);

  CHECK(lv_obj_get_scroll_top(list) == 0);

  lv_obj_delete(list);
}

TEST_CASE_METHOD(LVGLFixture, "A target that its next rows do not contain is dropped", "[List]")
{
  GrowingList growing;
  Compose::Widget root(m_root);
  buildGrowingList(root, &growing);
  auto *list = lv_obj_get_child(m_root, 0);
  lv_obj_update_layout(m_root);

  growing.target = c_targetBeyondFirstModel;
  growing.size = c_visibleItems + 1;
  growing.size = c_itemCount;
  lv_obj_update_layout(m_root);

  CHECK(lv_obj_get_scroll_top(list) == 0);

  lv_obj_delete(list);
}
