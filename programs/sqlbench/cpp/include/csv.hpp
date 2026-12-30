#pragma once

#include <string>

#include "pager.hpp"

namespace sqlb {

/// Adds the rows of a CSV file to a table (spec/m2.md section 2).
void insertCsv(Pager& pager, TableId table, const std::string& path);

/// Checks the whole file, past the cache, and says what is in it (spec/format.md section 9).
void checkFile(Pager& pager);

}  // namespace sqlb
