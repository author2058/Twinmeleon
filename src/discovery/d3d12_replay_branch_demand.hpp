#pragma once

namespace twinmeleon::downstream_replay {
struct branch_demand {
    unsigned mask=3,early=3;
    void begin(bool independent) noexcept { mask=early=independent?0u:3u; }
    void early_outputs(unsigned returned) noexcept { mask=early=returned&3u; }
    void late_outputs(unsigned returned) noexcept { mask|=returned&3u; }
    bool uses(unsigned side) const noexcept { return (mask&(1u<<side))!=0; }
    bool first(unsigned side) const noexcept { return !(mask&((1u<<side)-1u)); }
    bool last(unsigned side) const noexcept { return !(mask&~((2u<<side)-1u)); }
};
}
