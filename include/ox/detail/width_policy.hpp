#pragma once

#include <algorithm>
#include <esc/layout.hpp>
#include <vector>

namespace ox::detail {
inline auto same_width_policy(esc::WidthPolicy a, esc::WidthPolicy b) -> bool
{
    return a.ambiguous == b.ambiguous && a.emoji == b.emoji &&
           a.clusters == b.clusters && a.orphan_marks == b.orphan_marks &&
           a.unassigned == b.unassigned &&
           std::ranges::equal(a.overrides, b.overrides, [](auto x, auto y) {
               return x.scalar == y.scalar && x.cells == y.cells;
           });
}

/// WidthPolicy borrows its override span. Cached measurements must own that data.
class OwnedWidthPolicy {
   public:
    /// Return a policy whose override span borrows from this object.
    auto get() const -> esc::WidthPolicy
    {
        auto copy = policy_;
        copy.overrides = overrides_;
        return copy;
    }
    /// Replace the policy and copy its scalar-width overrides.
    void set(esc::WidthPolicy value)
    {
        std::vector<esc::ScalarWidthOverride> copy(value.overrides.begin(),
                                                   value.overrides.end());
        overrides_.swap(copy);
        value.overrides = {};
        policy_ = value;
    }

   private:
    esc::WidthPolicy policy_;
    std::vector<esc::ScalarWidthOverride> overrides_;
};
}  // namespace ox::detail
