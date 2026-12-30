#include "commands.hpp"

#include <algorithm>
#include <functional>
#include <optional>
#include <queue>
#include <string>
#include <unordered_map>
#include <vector>

#include "diag.hpp"
#include "lines.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

/// Names in the order in which they came first, and what has to come after each of them.
class Graph {
public:
    std::size_t add(std::string_view name) {
        const auto [place, isNew] = places_.try_emplace(name, nodes_.size());
        if (isNew) nodes_.push_back({name, {}, 0});
        return place->second;
    }
    void connect(std::size_t before, std::size_t after) {
        if (before != after) nodes_[before].next.push_back(after);
    }

    /// Prints the names in order. Of those that can be next, the oldest one is. Returns how often a loop had to be cut.
    int print(const std::string& input) {
        for (Node& node : nodes_) {
            std::ranges::sort(node.next);
            const auto repeated = std::ranges::unique(node.next);
            node.next.erase(repeated.begin(), repeated.end());
            for (std::size_t next : node.next) nodes_[next].waitsFor++;
        }
        std::priority_queue<std::size_t, std::vector<std::size_t>, std::greater<>> ready;
        for (std::size_t i = 0; i < nodes_.size(); i++)
            if (nodes_[i].waitsFor == 0) ready.push(i);
        std::vector<bool> isPrinted(nodes_.size());
        std::size_t oldest = 0;
        int loops = 0;
        for (std::size_t left = nodes_.size(); left > 0; left--) {
            std::size_t i;
            if (!ready.empty()) {
                i = ready.top();
                ready.pop();
            } else {
                while (isPrinted[oldest]) oldest++;
                i = oldest;
                FileError(input, "input contains a loop").report();
                loops++;
            }
            isPrinted[i] = true;
            out.print(nodes_[i].name, '\n');
            for (std::size_t next : nodes_[i].next)
                if (--nodes_[next].waitsFor == 0 && !isPrinted[next]) ready.push(next);
        }
        return loops;
    }

private:
    struct Node {
        std::string_view name;
        std::vector<std::size_t> next;
        std::size_t waitsFor;
    };
    std::vector<Node> nodes_;
    std::unordered_map<std::string_view, std::size_t> places_;
};

}  // namespace

int runTsort(Args args) {
    const std::string name = inputOperand(operandsOnly(args));
    const std::string data = readInput(name);
    Graph graph;
    std::optional<std::size_t> before;
    for (auto at = data.begin(); (at = std::find_if_not(at, data.end(), isSpace)) != data.end();) {
        const auto end = std::find_if(at, data.end(), isSpace);
        const std::size_t node = graph.add({at, end});
        if (before) graph.connect(*before, node);
        before = before ? std::nullopt : std::optional(node);
        at = end;
    }
    if (before) throw FileError(name, "invalid input");
    return graph.print(name) > 0 ? 1 : 0;
}

}  // namespace toolb
