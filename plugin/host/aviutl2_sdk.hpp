#pragma once
// AviUtl2 SDK のヘッダを正しい順に include するためのもの
// 元: yumditto/AviUtl2_Element3D plugin/common/aviutl2_sdk.hpp (024efc0)
// SDK のヘッダは LPCWSTR / BYTE / int64_t / std::size_t を自前で include せずに使うので、先に用意する
#include <cstddef>
#include <cstdint>

#include <windows.h>

#include "filter2.h"
#include "logger2.h"
#include "plugin2.h"
