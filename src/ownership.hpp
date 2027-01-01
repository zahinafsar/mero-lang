#pragma once

#include "ast.hpp"

namespace mero {

const Expression &withoutCasts(const Expression &expression);
bool isJoined(const Expression &expression);
bool isTextView(const CallExpression &call);
bool ownsTemporary(const Expression &expression);
bool ownsArray(const Expression &expression);
bool ownsLevel(const Expression &expression, int depth);
bool returnsOwned(const Expression &callback, int depth);
bool ownsElements(const Expression &expression);

}
