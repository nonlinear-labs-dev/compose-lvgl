#pragma once
#include <cstddef>
#include <optional>

namespace Compose
{
  struct Cursor
  {
    std::optional<size_t> characterIndex;
    bool operator==(const Cursor &) const = default;

    static Cursor NONE()
    {
      return {};
    }
  };
}
