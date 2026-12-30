// S5 の場面: フィルタ効果「輪郭ストローク」 (docs/s5-sources.md)
#include "panel.hpp"

namespace stroke::host_test {

void effect_scenes(FakeHost& host) {
    host.use(Effect::Outline);
    host.use(Effect::Media);
}

}  // namespace stroke::host_test
