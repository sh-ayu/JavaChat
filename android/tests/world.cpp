#include "../src/WorldQueue.hpp"
#include <cassert>
using namespace javachat::android;
int main() {
    WorldQueue queue;
    std::deque<Pending> batch;
    assert(!queue.take(queue.current(), batch));
    queue.enter();
    const auto old = queue.current();
    queue.push(old, {"old", 1, 1});
    queue.leave();
    queue.enter();
    const auto next = queue.current();
    queue.enter();
    assert(next != old && next == queue.current());
    queue.push(next, {"welcome", 2, 1});
    queue.push(old, {"late", 3, 1});
    assert(!queue.take(old, batch));
    assert(queue.take(next, batch));
    assert(batch.size() == 1 && batch.front().text == "welcome");
    batch.clear();
    for (int i=0;i<101;++i) queue.push(next, {"msg", double(i), 1});
    assert(queue.take(next, batch));
    assert(batch.size() == 100 && batch.front().time == 1);
}
