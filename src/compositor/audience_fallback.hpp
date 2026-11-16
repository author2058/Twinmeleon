#pragma once

namespace twinmeleon {
template<class View> struct audience_inputs {View a,b;};
// A missing side uses the current final game image, already in display color.
template<class View> audience_inputs<View> select_audience_inputs(View a,View b,View native,
    unsigned available) noexcept {
    return {(available&1)?a:native,(available&2)?b:native};
}
}
