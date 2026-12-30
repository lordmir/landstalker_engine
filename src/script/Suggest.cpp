// The "did you mean" of the host's messages: a field's, flag's, variable's, module's or global's
// name the script misspelt

#include "HostImpl.h"

#include <algorithm>
#include <vector>

namespace script
{
    namespace
    {
        // The edit distance of a and b (insertions, deletions, substitutions)
        std::size_t Distance(std::string_view a, std::string_view b)
        {
            std::vector<std::size_t> row(b.size() + 1);
            for (std::size_t j = 0; j <= b.size(); ++j)
            {
                row[j] = j;
            }
            for (std::size_t i = 1; i <= a.size(); ++i)
            {
                std::size_t diagonal = row[0];
                row[0] = i;
                for (std::size_t j = 1; j <= b.size(); ++j)
                {
                    const std::size_t above = row[j];
                    row[j] = std::min({row[j] + 1, row[j - 1] + 1, diagonal + (a[i - 1] == b[j - 1] ? 0 : 1)});
                    diagonal = above;
                }
            }
            return row[b.size()];
        }
    }

    std::string Suggest(std::string_view name, std::span<const std::string_view> names)
    {
        if (name.size() > MAX_NAME)
        {
            return {}; // no name is that long: and the distance's work grows with the name's square
        }
        std::string best;
        std::size_t best_distance = 3;
        for (const std::string_view candidate : names)
        {
            if (candidate.size() > MAX_NAME || candidate == name)
            {
                continue;
            }
            const std::size_t distance = Distance(name, candidate);
            if (distance < best_distance)
            {
                best_distance = distance;
                best = candidate;
            }
        }
        return best;
    }
}
