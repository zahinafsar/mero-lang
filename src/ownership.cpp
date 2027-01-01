#include "ownership.hpp"

#include <algorithm>

namespace mero {

const Expression &withoutCasts(const Expression &expression) {
  const Expression *plain = &expression;
  while (plain->kind == ExpressionKind::Cast) {
    plain = static_cast<const CastExpression &>(*plain).operand.get();
  }
  return *plain;
}

bool isJoined(const Expression &expression) {
  if (expression.type != Type::String) {
    return false;
  }
  if (expression.kind == ExpressionKind::Template || expression.kind == ExpressionKind::Binary) {
    return true;
  }
  return expression.kind == ExpressionKind::Call &&
         static_cast<const CallExpression &>(expression).builtin == Builtin::ToString;
}

bool isTextView(const CallExpression &call) {
  if (call.type != Type::String || call.arguments.empty() || call.arguments[0]->type != Type::String) {
    return false;
  }
  if (call.callKind == CallKind::Builtin) {
    return call.builtin == Builtin::Slice || call.builtin == Builtin::Trim;
  }
  return call.callKind == CallKind::Function && call.function->returnsView;
}

bool ownsTemporary(const Expression &expression) {
  if (isJoined(expression)) {
    return true;
  }
  if (expression.kind == ExpressionKind::Await) {
    return expression.type == Type::String && static_cast<const AwaitExpression &>(expression).isFresh;
  }
  if (expression.kind == ExpressionKind::Index) {
    const auto &index = static_cast<const IndexExpression &>(expression);
    return index.object->type == Type::String && ownsTemporary(*index.object);
  }
  if (expression.kind != ExpressionKind::Call) {
    return false;
  }
  const auto &call = static_cast<const CallExpression &>(expression);
  if (isTextView(call)) {
    return ownsTemporary(*call.arguments[0]);
  }
  if (call.isFresh && call.type == Type::String) {
    return true;
  }
  return call.builtin == Builtin::Join || call.builtin == Builtin::Replace;
}

bool ownsArray(const Expression &expression) {
  if (expression.type.kind != TypeKind::Array) {
    return false;
  }
  if (expression.kind == ExpressionKind::Array || expression.kind == ExpressionKind::New) {
    return true;
  }
  if (expression.kind == ExpressionKind::Await) {
    return static_cast<const AwaitExpression &>(expression).isFresh;
  }
  if (expression.kind != ExpressionKind::Call) {
    return false;
  }
  const auto &call = static_cast<const CallExpression &>(expression);
  if (call.isFresh) {
    return true;
  }
  if (call.builtin == Builtin::Sort || (call.function != nullptr && call.function->returnsFirst)) {
    return ownsArray(withoutCasts(*call.arguments[0]));
  }
  return call.builtin == Builtin::Map || call.builtin == Builtin::Filter || call.builtin == Builtin::Split;
}

bool ownsLevel(const Expression &expression, int depth) {
  const Expression &value = withoutCasts(expression);
  if (depth == 0) {
    return ownsTemporary(value) || ownsArray(value);
  }
  if (!ownsArray(value)) {
    return false;
  }
  if (value.kind == ExpressionKind::Array) {
    const std::vector<ExpressionPointer> &elements = static_cast<const ArrayExpression &>(value).elements;
    return !elements.empty() && std::all_of(elements.begin(), elements.end(), [&](const ExpressionPointer &element) {
      return element->kind != ExpressionKind::Spread && ownsLevel(*element, depth - 1);
    });
  }
  if (value.kind != ExpressionKind::Call) {
    return false;
  }
  const auto &call = static_cast<const CallExpression &>(value);
  if (call.builtin == Builtin::Sort || call.builtin == Builtin::Filter ||
      (call.function != nullptr && (call.function->returnsFirst || call.function->keepsFirst))) {
    return ownsLevel(*call.arguments[0], depth);
  }
  if (call.function != nullptr && call.function->flattens) {
    return ownsLevel(*call.arguments[0], depth + 1);
  }
  if (call.builtin != Builtin::Map) {
    return false;
  }
  return returnsOwned(*call.arguments[1], depth - 1);
}

bool returnsOwned(const Expression &callback, int depth) {
  if (callback.kind != ExpressionKind::Function) {
    return false;
  }
  const std::vector<const ReturnStatement *> &returned =
      static_cast<const FunctionExpression &>(callback).function->returned;
  return !returned.empty() && std::all_of(returned.begin(), returned.end(), [&](const ReturnStatement *statement) {
    return statement->value && ownsLevel(*statement->value, depth);
  });
}

bool ownsElements(const Expression &expression) {
  return ownsLevel(expression, 1);
}

}
