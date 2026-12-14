#include "compose/widgets/handler/DragDrop.h"

#include "compose/widgets/Widget.h"
#include <compose/input/TouchIndev.h>
#include "reactive/Deferrer.h"
#include "src/core/lv_obj_pos.h"
#include "src/misc/lv_area_private.h"
#include "src/misc/lv_async.h"

#include <algorithm>
#include <cassert>

namespace Compose
{
  namespace
  {
    constexpr int c_dragDetectionHysteresis = 20;
    constexpr int c_dragAxisDecisionHysteresis = 4;

    bool hasMultiTouch(lv_indev_t *indev)
    {
      return activeTouchCount(indev) > 1;
    }

    bool isPointInside(lv_obj_t *widget, const lv_point_t &point)
    {
      lv_area_t coords;
      lv_obj_get_coords(widget, &coords);
      return lv_area_is_point_on(&coords, &point, 0);
    }

    bool isPointInClickArea(lv_obj_t *widget, const lv_point_t &point)
    {
      lv_area_t clickArea;
      lv_obj_get_click_area(widget, &clickArea);
      return lv_area_is_point_on(&clickArea, &point, 0);
    }

    bool canChildrenContainPoint(lv_obj_t *widget, const lv_point_t &point)
    {
      return lv_obj_has_flag(widget, LV_OBJ_FLAG_OVERFLOW_VISIBLE) || isPointInside(widget, point);
    }

    lv_obj_t *findWidgetAt(lv_obj_t *widget, const lv_point_t &point)
    {
      lv_obj_t *result = nullptr;

      if(!lv_obj_has_flag(widget, LV_OBJ_FLAG_HIDDEN) && canChildrenContainPoint(widget, point))
      {
        const auto children = lv_obj_get_child_count(widget);

        for(uint32_t i = children; i > 0 && !result; --i)
        {
          if(auto *child = lv_obj_get_child(widget, i - 1))
          {
            result = findWidgetAt(child, point);
          }
        }

        if(!result && isPointInside(widget, point))
        {
          result = widget;
        }
      }

      return result;
    }

    std::string sourceKeyForType(const std::string &type)
    {
      return std::string("DragDropSource_") + type;
    }

    std::string targetKeyForType(const std::string &type)
    {
      return std::string("DragDropTarget_") + type;
    }

    struct DeferredDrop
    {
      DragDropContext::Setter setter;
      nlohmann::json content;
    };

    void runDeferredDrop(void *userData)
    {
      Reactive::Deferrer deferrer;
      std::unique_ptr<DeferredDrop> drop(static_cast<DeferredDrop *>(userData));
      drop->setter(drop->content);
    }

    bool isStartingConditionMet(const DragDrop::DragDropForContent::Source::StartingCondition::Condition condition, int xDiff, int yDiff)
    {
      const auto absX = std::abs(xDiff);
      const auto absY = std::abs(yDiff);
      auto isMet = true;
      if(condition == DragDrop::DragDropForContent::Source::StartingCondition::HorizontalMove)
      {
        isMet = absX > absY;
      }
      else if(condition == DragDrop::DragDropForContent::Source::StartingCondition::VerticalMove)
      {
        isMet = absY > absX;
      }
      else if(condition == DragDrop::DragDropForContent::Source::StartingCondition::LongPress)
      {
        isMet = false;
      }
      return isMet;
    }

    void suppressScrollableAncestors(DragDrop::DragDropForContent::Source::Data *self)
    {
      if(!self->m_suppressedScrollables.empty())
      {
        return;
      }

      auto *candidate = lv_obj_get_parent(self->m_handle);
      while(candidate)
      {
        if(lv_obj_has_flag(candidate, LV_OBJ_FLAG_SCROLLABLE))
        {
          lv_obj_stop_scroll_anim(candidate);
          lv_obj_remove_flag(candidate, LV_OBJ_FLAG_SCROLLABLE);
          self->m_suppressedScrollables.push_back(candidate);
        }

        candidate = lv_obj_get_parent(candidate);
      }
    }

    void restoreScrollableAncestors(DragDrop::DragDropForContent::Source::Data *self)
    {
      for(auto *suppressed : self->m_suppressedScrollables)
      {
        if(suppressed && lv_obj_is_valid(suppressed))
        {
          lv_obj_add_flag(suppressed, LV_OBJ_FLAG_SCROLLABLE);
        }
      }

      self->m_suppressedScrollables.clear();
    }

    using SourceData = DragDrop::DragDropForContent::Source::Data;
    using StartDecision = SourceData::StartDecision;

    void decideStart(SourceData *self, int xDiff, int yDiff)
    {
      const auto meetsStartingCondition = isStartingConditionMet(self->m_startingCondition, xDiff, yDiff);
      self->m_startDecision = meetsStartingCondition ? StartDecision::AllowDrag : StartDecision::BlockDrag;

      if(self->m_startDecision == StartDecision::AllowDrag && self->m_startingCondition != DragDrop::DragDropForContent::Source::StartingCondition::AnyMove)
        suppressScrollableAncestors(self);
    }

    void allowDragInAnyDirection(SourceData *self)
    {
      self->m_startDecision = StartDecision::AllowDrag;
      suppressScrollableAncestors(self);
    }

    void startDragWhenFarEnough(SourceData *self, lv_point_t point)
    {
      const auto xDiff = point.x - self->m_startPos->x;
      const auto yDiff = point.y - self->m_startPos->y;
      const auto distance = std::sqrt(xDiff * xDiff + yDiff * yDiff);

      if(self->m_startDecision == StartDecision::Undecided && distance > c_dragAxisDecisionHysteresis)
        decideStart(self, xDiff, yDiff);

      if(self->m_startDecision == StartDecision::AllowDrag && distance > c_dragDetectionHysteresis)
        DragDropContext::get().setSource(self->m_handle, self->m_type, self->m_offset.x, self->m_offset.y, point.x, point.y, self->m_getter, self->m_dragWidgetBuilder);
    }

    void forgetTheDrag(SourceData *self)
    {
      restoreScrollableAncestors(self);
      self->m_draggingIndev = nullptr;
      self->m_startPos.reset();
      self->m_startDecision = StartDecision::Undecided;
    }

    void endPressWithoutClicking(lv_indev_t *finger)
    {
      lv_indev_reset(finger, nullptr);
    }

    void dropWhereTheFingerLetGo(SourceData *self)
    {
      auto *finger = self->m_draggingIndev;
      const auto wasDragging = DragDropContext::get().isDragging();
      forgetTheDrag(self);
      DragDropContext::get().resetSource(self->m_handle);

      if(wasDragging)
        endPressWithoutClicking(finger);
    }

    void abandonTheDrag(SourceData *self)
    {
      forgetTheDrag(self);
      DragDropContext::get().cancelSource(self->m_handle);
    }

    void followDraggingFinger(SourceData *self, lv_indev_t *indev)
    {
      lv_point_t point;
      lv_indev_get_point(indev, &point);

      if(self->m_startPos)
      {
        if(!DragDropContext::get().isDragging())
          startDragWhenFarEnough(self, point);

        if(DragDropContext::get().isDragging())
          DragDropContext::get().onDragOver(self->m_handle, findWidgetAt(lv_screen_active(), point), point.x, point.y);
      }
    }

    int scaleOffset(int offset, int32_t draggedSize, int32_t proxySize)
    {
      if(draggedSize <= 0)
        return offset;

      return static_cast<int>((offset * proxySize + draggedSize / 2) / draggedSize);
    }

    // The grab point is measured in the dragged widget. A proxy of a different size has to map it
    // into its own geometry, otherwise it does not stay under the finger.
    std::pair<int, int> grabPointInProxy(lv_obj_t *dragged, lv_obj_t *proxy, int offsetX, int offsetY)
    {
      return { scaleOffset(offsetX, lv_obj_get_width(dragged), lv_obj_get_width(proxy)), scaleOffset(offsetY, lv_obj_get_height(dragged), lv_obj_get_height(proxy)) };
    }
  }

  DragDropContext &DragDropContext::get()
  {
    static DragDropContext instance;
    return instance;
  }

  void DragDropContext::setSource(lv_obj_t *self, const std::string &type, int offsetX, int offsetY, int rootX, int rootY, const Getter &getter,
                                  const DragWidgetBuilder &dragWidgetBuilder)
  {
    if(!m_source.peek())
    {
      m_source = std::make_unique<Source>(self, type, offsetX, offsetY, rootX, rootY, getter, dragWidgetBuilder);
    }
  }

  void DragDropContext::resetSource(lv_obj_t *self)
  {
    if(auto *source = m_source.peek().get())
    {
      if(source->m_widget == self)
      {
        std::unique_ptr<DeferredDrop> deferredDrop;

        if(source->m_currentTarget)
        {
          for(const auto &target : m_targets)
          {
            if(target->m_widget == source->m_currentTarget && target->m_type == source->m_type)
            {
              if(auto content = source->m_getter())
              {
                deferredDrop = std::make_unique<DeferredDrop>(DeferredDrop { target->m_setter, std::move(*content) });
              }

              break;
            }
          }
        }

        setCurrentTarget(*source, nullptr);
        m_source = nullptr;

        if(deferredDrop)
        {
          const auto res = lv_async_call(runDeferredDrop, deferredDrop.release());
          assert(res == LV_RESULT_OK);
        }
      }
    }
  }

  void DragDropContext::cancelSource(lv_obj_t *self)
  {
    if(auto *source = m_source.peek().get())
    {
      if(source->m_widget == self)
      {
        setCurrentTarget(*source, nullptr);
        m_source = nullptr;
      }
    }
  }

  void DragDropContext::addTarget(lv_obj_t *self, const std::string &type, const Setter &setter, const DragOver &dragOver)
  {
    m_targets.push_back(std::make_unique<Target>(self, type, setter, dragOver));
  }

  // A target that disappears mid drag cannot react to being left, so its hover is dropped silently.
  void DragDropContext::removeTarget(lv_obj_t *self, const std::string &type)
  {
    if(auto *source = m_source.peek().get())
      if(source->m_currentTarget == self)
        source->m_currentTarget = nullptr;

    std::erase_if(m_targets, [=](const auto &target) { return target->m_widget == self && target->m_type == type; });
  }

  void DragDropContext::setCurrentTarget(Source &source, lv_obj_t *target)
  {
    if(source.m_currentTarget != target)
    {
      notifyDragOver(source.m_currentTarget, source.m_type, std::nullopt);
      source.m_currentTarget = target;
      notifyDragOver(target, source.m_type, source.m_getter());
    }
  }

  // The callback is copied out first: it may rebuild widgets and thus change m_targets.
  void DragDropContext::notifyDragOver(lv_obj_t *widget, const std::string &type, const std::optional<nlohmann::json> &content)
  {
    DragOver dragOver;

    for(const auto &target : m_targets)
      if(target->m_widget == widget && target->m_type == type)
        dragOver = target->m_dragOver;

    if(dragOver)
      dragOver(content);
  }

  void DragDropContext::onDragOver(lv_obj_t *dragSource, lv_obj_t *targetProspect, int rootX, int rootY)
  {
    if(auto *source = m_source.peek().get())
    {
      if(source->m_widget == dragSource)
      {
        source->m_dragPosition = lv_point_t { rootX, rootY };

        if(source->m_dragWidget)
        {
          lv_obj_set_pos(source->m_dragWidget, rootX - source->m_dragWidgetOffset.first, rootY - source->m_dragWidgetOffset.second);
        }

        auto *target = findTargetAbove(*source, targetProspect);
        setCurrentTarget(*source, target ? target : findTargetAround(*source, lv_point_t { rootX, rootY }));
      }
    }
  }

  lv_obj_t *DragDropContext::findTargetAbove(const Source &source, lv_obj_t *prospect) const
  {
    auto *candidate = prospect;
    lv_obj_t *found = nullptr;

    while(candidate && !found)
    {
      if(std::ranges::any_of(m_targets, [&](const auto &target) { return target->m_widget == candidate && target->m_type == source.m_type; }))
        found = candidate;

      candidate = lv_obj_get_parent(candidate);
    }

    return found;
  }

  lv_obj_t *DragDropContext::findTargetAround(const Source &source, const lv_point_t &point) const
  {
    const auto around = std::ranges::find_if(m_targets,
                                             [&](const auto &target)
                                             {
                                               return target->m_type == source.m_type && lv_obj_is_visible(target->m_widget)
                                                   && isPointInClickArea(target->m_widget, point);
                                             });

    return around != m_targets.end() ? (*around)->m_widget : nullptr;
  }

  bool DragDropContext::isCurrentTarget(lv_obj_t *widget) const
  {
    bool result = false;

    if(auto *source = m_source.get().get())
    {
      result = source->m_currentTarget == widget && widget != source->m_widget;
    }

    return result;
  }

  bool DragDropContext::isDragging() const
  {
    return m_source != nullptr;
  }

  std::optional<std::string> DragDropContext::getDraggedType() const
  {
    if(auto *source = m_source.get().get())
    {
      return source->m_type;
    }
    return { };
  }

  DragDropContext::Source::Source(lv_obj_t *widget, const std::string &type, int offsetX, int offsetY, int rootX, int rootY, const Getter &getter,
                                  const DragWidgetBuilder &dragWidgetBuilder)
      : m_widget(widget)
      , m_type(type)
      , m_getter(getter)
      , m_dragWidgetBuilder(dragWidgetBuilder)
      , m_dragPosition { rootX, rootY }
      , m_dragWidgetOffset { offsetX, offsetY }
  {
    m_dragWidget = lv_obj_create(lv_layer_top());
    lv_obj_add_flag(m_dragWidget, LV_OBJ_FLAG_FLOATING);
    lv_obj_add_flag(m_dragWidget, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_remove_flag(m_dragWidget, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(m_dragWidget, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_border_width(m_dragWidget, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(m_dragWidget, 0, LV_PART_MAIN);
    lv_obj_set_style_margin_all(m_dragWidget, 0, LV_PART_MAIN);

    if(m_dragWidgetBuilder)
    {
      lv_obj_set_size(m_dragWidget, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
      lv_obj_set_style_bg_opa(m_dragWidget, LV_OPA_TRANSP, LV_PART_MAIN);

      Widget w(m_dragWidget);
      m_dragWidgetBuilder(w);
      lv_obj_update_layout(m_dragWidget);
      m_dragWidgetOffset = grabPointInProxy(widget, m_dragWidget, offsetX, offsetY);
    }
    else
    {
      lv_area_t coords;
      lv_obj_get_coords(widget, &coords);
      const auto width = coords.x2 - coords.x1 + 1;
      const auto height = coords.y2 - coords.y1 + 1;
      lv_obj_set_size(m_dragWidget, width, height);
#if !LV_USE_SNAPSHOT
#error "LV_USE_SNAPSHOT must be enabled for default drag proxy rendering"
#else
      m_snapshot = lv_snapshot_take(widget, LV_COLOR_FORMAT_ARGB8888);
      assert(m_snapshot != nullptr);
      auto *image = lv_image_create(m_dragWidget);
      lv_image_set_src(image, m_snapshot);
      lv_obj_center(image);
      lv_obj_set_style_bg_opa(m_dragWidget, LV_OPA_TRANSP, LV_PART_MAIN);
#endif
    }

    lv_obj_set_pos(m_dragWidget, rootX - m_dragWidgetOffset.first, rootY - m_dragWidgetOffset.second);
  }

  DragDropContext::Source::~Source()
  {
    if(m_dragWidget && lv_obj_is_valid(m_dragWidget))
    {
      lv_obj_del(m_dragWidget);
      m_dragWidget = nullptr;
    }

    if(m_snapshot)
    {
      lv_draw_buf_destroy(m_snapshot);
      m_snapshot = nullptr;
    }
  }

  DragDropContext::Target::Target(lv_obj_t *widget, const std::string &type, const Setter &setter, const DragOver &dragOver)
      : m_widget(widget)
      , m_type(type)
      , m_setter(setter)
      , m_dragOver(dragOver)
  {
  }

  Drag::Data::Data(lv_obj_t *handle, const BeginCB &beginCB, const UpdateCB &updateCB, const EndCB &endCB)
      : m_handle(handle)
      , m_begin(beginCB)
      , m_update(updateCB)
      , m_end(endCB)
  {
    m_pressHandler = lv_obj_add_event_cb(
        m_handle,
        [](lv_event_t *e)
        {
          Reactive::Deferrer deferrer;
          if(auto *self = static_cast<Data *>(lv_event_get_user_data(e)))
          {
            if(auto *indev = lv_event_get_indev(e))
            {
              if(hasMultiTouch(indev))
              {
                return;
              }

              lv_point_t current;
              lv_indev_get_point(indev, &current);
              self->m_lastPos = current;
              self->m_begin();
            }
          }
        },
        LV_EVENT_PRESSED, this);

    m_pressingHandler = lv_obj_add_event_cb(
        m_handle,
        [](lv_event_t *e)
        {
          Reactive::Deferrer deferrer;
          if(auto *self = static_cast<Data *>(lv_event_get_user_data(e)))
          {
            if(auto *indev = lv_event_get_indev(e))
            {
              if(hasMultiTouch(indev))
              {
                if(self->m_lastPos)
                {
                  self->m_lastPos.reset();
                  self->m_end();
                }

                return;
              }

              lv_point_t current;
              lv_indev_get_point(indev, &current);

              if(self->m_lastPos)
              {
                self->m_update(current.x - self->m_lastPos->x, current.y - self->m_lastPos->y);
              }

              self->m_lastPos = current;
            }
          }
        },
        LV_EVENT_PRESSING, this);

    auto endDrag = [](lv_event_t *e)
    {
      Reactive::Deferrer deferrer;
      if(auto *self = static_cast<Data *>(lv_event_get_user_data(e)))
      {
        if(self->m_lastPos)
        {
          self->m_lastPos.reset();
          self->m_end();
        }
      }
    };

    m_releaseHandler = lv_obj_add_event_cb(m_handle, endDrag, LV_EVENT_RELEASED, this);
    m_pressLostHandler = lv_obj_add_event_cb(m_handle, endDrag, LV_EVENT_PRESS_LOST, this);
  }

  Drag::Data::~Data()
  {
    if(lv_obj_is_valid(m_handle))
    {
      lv_obj_remove_event_dsc(m_handle, m_pressHandler);
      lv_obj_remove_event_dsc(m_handle, m_pressingHandler);
      lv_obj_remove_event_dsc(m_handle, m_releaseHandler);
      lv_obj_remove_event_dsc(m_handle, m_pressLostHandler);
    }
  }

  Drag::Begin::Begin(Drag *self)
      : m_self(self)
  {
  }

  void Drag::Begin::operator<<(const BeginCB &cb) const
  {
    m_self->m_begin = cb;
  }

  Drag::Update::Update(Drag *self)
      : m_self(self)
  {
  }

  void Drag::Update::operator<<(const UpdateCB &cb) const
  {
    m_self->m_update = cb;
  }

  Drag::End::End(Drag *self)
      : m_self(self)
  {
  }

  void Drag::End::operator<<(const EndCB &cb) const
  {
    m_self->m_end = cb;
  }

  Drag::Drag(BaseWidget &w)
      : self(w)
      , begin(this)
      , update(this)
      , end(this)
  {
  }

  void Drag::operator<<(const std::function<void(Drag *it)> &cb)
  {
    cb(this);

    auto &data = self.ensureDataForKeyExistsOwning<Data>("DragHandlerData", [this] { return new Data(self.getHandle(), m_begin, m_update, m_end); });
    data.m_begin = m_begin;
    data.m_update = m_update;
    data.m_end = m_end;
  }

  DragDrop::DragDropForContent::Source::Data::Data(lv_obj_t *handle, std::string type, const Getter &getter, const DragDropContext::DragWidgetBuilder &dragWidgetBuilder,
                                                   StartingCondition::Condition startingCondition)
      : m_handle(handle)
      , m_type(std::move(type))
      , m_getter(getter)
      , m_dragWidgetBuilder(dragWidgetBuilder)
      , m_startingCondition(startingCondition)
      , m_offset { 0, 0 }
  {
    m_pressHandler = lv_obj_add_event_cb(
        m_handle,
        [](lv_event_t *e)
        {
          Reactive::Deferrer deferrer;
          if(auto *self = static_cast<Data *>(lv_event_get_user_data(e)))
          {
            if(auto *indev = lv_event_get_indev(e))
            {
              if(hasMultiTouch(indev))
              {
                return;
              }

              lv_point_t point;
              lv_indev_get_point(indev, &point);
              self->m_draggingIndev = indev;
              self->m_startPos = point;
              self->m_startDecision = StartDecision::Undecided;
              restoreScrollableAncestors(self);

              lv_area_t widgetCoords;
              lv_obj_get_coords(self->m_handle, &widgetCoords);
              self->m_offset = lv_point_t { point.x - widgetCoords.x1, point.y - widgetCoords.y1 };
            }
          }
        },
        LV_EVENT_PRESSED, this);

    m_pressingHandler = lv_obj_add_event_cb(
        m_handle,
        [](lv_event_t *e)
        {
          Reactive::Deferrer deferrer;
          if(auto *self = static_cast<Data *>(lv_event_get_user_data(e)))
            if(auto *indev = lv_event_get_indev(e))
              if(indev == self->m_draggingIndev)
                followDraggingFinger(self, indev);
        },
        LV_EVENT_PRESSING, this);

    m_longPressHandler = lv_obj_add_event_cb(
        m_handle,
        [](lv_event_t *e)
        {
          Reactive::Deferrer deferrer;
          if(auto *self = static_cast<Data *>(lv_event_get_user_data(e)))
            if(lv_event_get_indev(e) == self->m_draggingIndev)
              allowDragInAnyDirection(self);
        },
        LV_EVENT_LONG_PRESSED, this);

    auto endDrag = [](lv_event_t *e)
    {
      Reactive::Deferrer deferrer;
      if(auto *self = static_cast<Data *>(lv_event_get_user_data(e)))
        if(lv_event_get_indev(e) == self->m_draggingIndev)
          dropWhereTheFingerLetGo(self);
    };

    m_releaseHandler = lv_obj_add_event_cb(m_handle, endDrag, LV_EVENT_RELEASED, this);
    m_pressLostHandler = lv_obj_add_event_cb(m_handle, endDrag, LV_EVENT_PRESS_LOST, this);

    m_indevResetHandler = lv_obj_add_event_cb(
        m_handle,
        [](lv_event_t *e) {
          Reactive::Deferrer deferrer;
          if(auto *self = static_cast<Data *>(lv_event_get_user_data(e)))
            if(lv_event_get_param(e) == self->m_draggingIndev)
              abandonTheDrag(self);
        },
        LV_EVENT_INDEV_RESET, this);
  }

  DragDrop::DragDropForContent::Source::Data::~Data()
  {
    restoreScrollableAncestors(this);
    DragDropContext::get().cancelSource(m_handle);

    if(lv_obj_is_valid(m_handle))
    {
      lv_obj_remove_event_dsc(m_handle, m_pressHandler);
      lv_obj_remove_event_dsc(m_handle, m_pressingHandler);
      lv_obj_remove_event_dsc(m_handle, m_longPressHandler);
      lv_obj_remove_event_dsc(m_handle, m_releaseHandler);
      lv_obj_remove_event_dsc(m_handle, m_pressLostHandler);
      lv_obj_remove_event_dsc(m_handle, m_indevResetHandler);
    }
  }

  DragDrop::DragDropForContent::Source::Source(DragDropForContent *self)
      : self(self)
  {
  }

  void DragDrop::DragDropForContent::Source::setModifier(StartingCondition condition)
  {
    m_startingCondition = condition.it;

    const auto key = sourceKeyForType(self->type);
    BaseWidget owner(self->ownerHandle);
    if(auto *source = owner.getData<Data>(key))
    {
      source->m_startingCondition = condition.it;
    }
  }

  void DragDrop::DragDropForContent::Source::operator<<(const Getter &cb) const
  {
    const auto key = sourceKeyForType(self->type);
    BaseWidget owner(self->ownerHandle);
    auto &data = owner.ensureDataForKeyExistsOwning<Data>(key, [this, cb] { return new Data(self->ownerHandle, self->type, cb, self->buildDragWidget.get(), m_startingCondition); });
    data.m_getter = cb;
    lv_obj_set_flag(self->ownerHandle, LV_OBJ_FLAG_CLICKABLE, true);
  }

  DragDrop::DragDropForContent::Target::Target(DragDropForContent *self)
      : self(self)
  {
  }

  DragDrop::DragDropForContent::Target::Data::Data(lv_obj_t *handle, std::string type)
      : m_handle(handle)
      , m_type(std::move(type))
  {
    DragDropContext::get().addTarget(
        m_handle, m_type, [setter = m_setter](const nlohmann::json &content) { (*setter)(content); },
        [dragOver = m_dragOver](const std::optional<nlohmann::json> &content) { (*dragOver)(content); });
  }

  DragDrop::DragDropForContent::Target::Data::~Data()
  {
    DragDropContext::get().removeTarget(m_handle, m_type);
  }

  void DragDrop::DragDropForContent::Target::Data::setSetter(const Setter &setter)
  {
    *m_setter = setter;
  }

  void DragDrop::DragDropForContent::Target::Data::setDragOver(const DragOver &dragOver)
  {
    *m_dragOver = dragOver;
  }

  void DragDrop::DragDropForContent::Target::operator<<(const Setter &cb)
  {
    const auto key = targetKeyForType(self->type);
    BaseWidget owner(self->ownerHandle);
    auto &data = owner.ensureDataForKeyExistsOwning<Data>(key, [this] { return new Data(self->ownerHandle, self->type); });
    data.setSetter(cb);
  }

  DragDrop::DragDropForContent::DragOverTarget::DragOverTarget(DragDropForContent *self)
      : self(self)
  {
  }

  void DragDrop::DragDropForContent::DragOverTarget::operator<<(const Callback &cb)
  {
    const auto key = targetKeyForType(self->type);
    BaseWidget owner(self->ownerHandle);
    auto &data = owner.ensureDataForKeyExistsOwning<Target::Data>(key, [this] { return new Target::Data(self->ownerHandle, self->type); });
    data.setDragOver(cb);
  }

  DragDrop::DragDropForContent::BuildDragWidget::BuildDragWidget(DragDropForContent *self)
      : self(self)
  {
  }

  void DragDrop::DragDropForContent::BuildDragWidget::operator<<(const Builder &cb)
  {
    m_builder = cb;

    const auto key = sourceKeyForType(self->type);
    BaseWidget owner(self->ownerHandle);
    if(auto *source = owner.getData<DragDrop::DragDropForContent::Source::Data>(key))
    {
      source->m_dragWidgetBuilder = cb;
    }
  }

  const DragDrop::DragDropForContent::BuildDragWidget::Builder &DragDrop::DragDropForContent::BuildDragWidget::get() const
  {
    return m_builder;
  }

  DragDrop::DragDropForContent::DragDropForContent(lv_obj_t *ownerHandle, std::string type)
      : ownerHandle(ownerHandle)
      , type(std::move(type))
      , dragOver(this)
      , buildDragWidget(this)
  {
  }

  void DragDrop::DragDropForContent::operator<<(const std::function<void(DragDropForContent *it)> &cb)
  {
    source = std::make_unique<Source>(this);
    target = std::make_unique<Target>(this);
    source->setModifier(m_startingCondition);
    cb(this);
  }

  DragDrop::DragDrop(BaseWidget &w)
      : self(w)
  {
  }

  DragDrop::DragDropForContent &DragDrop::operator()(const std::string &type, DragDropForContent::Source::StartingCondition startingCondition)
  {
    if(!m_dragDropForContent->contains(type))
    {
      (*m_dragDropForContent)[type] = std::make_unique<DragDropForContent>(self.getHandle(), type);
    }

    auto &entry = *m_dragDropForContent->at(type);
    entry.m_startingCondition = startingCondition;
    if(entry.source)
    {
      entry.source->setModifier(startingCondition);
    }
    return entry;
  }
}
