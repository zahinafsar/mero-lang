#pragma once

#include "ast.hpp"

namespace trust {

bool check(Program &program, const std::vector<SourceFile> &sources);

}
