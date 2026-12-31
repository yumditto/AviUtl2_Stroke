#pragma once
// たくさんの同じ計算を、いくつかのスレッドで手分けする (docs/s4-dash-repeater.md の「重さ」)
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <future>
#include <thread>
#include <vector>

namespace stroke {

// count 個の仕事に使うスレッドの数。少ないときは、分ける手間の方が大きいので 1。
// 本体やほかのプラグインも計算するので、CPU の半分・most 個までにする
inline std::size_t worker_count(std::size_t count, std::size_t most = 4) {
    constexpr std::size_t kLeast = 16;
    return std::clamp<std::size_t>(std::min<std::size_t>(count / kLeast, std::thread::hardware_concurrency() / 2), 1, most);
}

// job(0) 〜 job(count - 1) を行う。順番は決まっていないので、job どうしは同じ物を書き換えないこと。
// 全部が終わってから戻る。job の中の例外は、ここから出る。step = 1 つのスレッドが一度に受け持つ、続いた仕事の数
template <typename Job>
void share_work(std::size_t count, std::size_t workers, const Job& job, std::size_t step = 4) {
    std::atomic<std::size_t> next{0};
    const auto run = [&] {
        for (std::size_t from = next.fetch_add(step); from < count; from = next.fetch_add(step)) {
            for (std::size_t i = from; i < std::min(from + step, count); ++i) job(i);
        }
    };
    std::vector<std::future<void>> others;  // 途中で例外が出ても、消えるときに終わりを待つ
    for (std::size_t i = 1; i < workers; ++i) others.push_back(std::async(std::launch::async, run));
    run();
    for (std::future<void>& f : others) f.get();
}

}  // namespace stroke
