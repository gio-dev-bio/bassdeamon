#pragma once
#include "Dsp.h"

namespace bassdeamon {
// Groups short events into 250 ms windows. Each displayed curve and its
// markers come from one real set of coefficients, even when focus moves.
class UnmaskDisplay {
public:
    bool update(const UnmaskResponse& response, double now, double analyzerHz) noexcept {
        if (response.activity >= .05) pending.keepStrongest(response);
        if (now < nextUpdate) return false;
        nextUpdate = now + 1. / std::min(analyzerHz, 4.);
        const bool changed = shown.activity >= .05 || pending.activity >= .05;
        shown = pending;
        pending = {};
        return changed;
    }
    bool clear() noexcept {
        const bool changed = shown.activity >= .05;
        *this = {};
        return changed;
    }
    UnmaskResponse shown;
private:
    UnmaskResponse pending;
    double nextUpdate = 0;
};

}
