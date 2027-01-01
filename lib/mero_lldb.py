import lldb

SHOWN = 200


def read_text(value):
    length = value.GetChildMemberWithName("length").GetValueAsUnsigned(0) & 0xFFFFFFFF
    address = value.GetChildMemberWithName("data").GetValueAsUnsigned(0)
    if length <= 0 or address == 0:
        return ""
    error = lldb.SBError()
    content = value.GetProcess().ReadMemory(address, min(length, SHOWN), error)
    if not error.Success():
        return None
    text = content.decode("utf-8", "replace")
    if length > SHOWN:
        text += "..."
    return text


def show_string(value, _):
    text = read_text(value.GetNonSyntheticValue())
    if text is None:
        return "unreadable"
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n") + '"'


def show_array(value, _):
    value = value.GetNonSyntheticValue()
    if value.GetType().IsPointerType():
        if value.GetValueAsUnsigned(0) == 0:
            return "null"
        value = value.Dereference().GetNonSyntheticValue()
    return "length " + str(value.GetChildMemberWithName("length").GetValueAsSigned(0))


class ArrayChildren:
    def __init__(self, value, _):
        self.value = value

    def update(self):
        value = self.value.GetNonSyntheticValue()
        if value.GetType().IsPointerType():
            value = value.Dereference().GetNonSyntheticValue()
        self.data = value.GetChildMemberWithName("data")
        self.length = max(0, value.GetChildMemberWithName("length").GetValueAsSigned(0))
        self.element = self.data.GetType().GetPointeeType()
        return False

    def num_children(self):
        return self.length

    def has_children(self):
        return self.length > 0

    def get_child_index(self, name):
        text = name.strip("[]")
        if text.isdigit():
            return int(text)
        return -1

    def get_child_at_index(self, index):
        if index < 0 or index >= self.length:
            return None
        offset = index * self.element.GetByteSize()
        return self.data.CreateChildAtOffset("[" + str(index) + "]", offset, self.element)


def is_union(type, _):
    return (
        type.GetNumberOfFields() > 1
        and type.GetFieldAtIndex(0).GetName() == "tag"
        and type.GetFieldAtIndex(1).GetName().startswith("as")
        and " | " in type.GetName()
    )


def find_active(value):
    value = value.GetNonSyntheticValue()
    tag = value.GetChildMemberWithName("tag").GetValueAsUnsigned(0)
    return tag, value.GetChildMemberWithName("as" + str(tag))


def show_union(value, _):
    tag, active = find_active(value)
    if not active.IsValid():
        return ["undefined", "null"][min(tag, 1)]
    return active.GetSummary() or active.GetValue() or ""


class UnionChildren:
    def __init__(self, value, _):
        self.value = value

    def update(self):
        self.active = find_active(self.value)[1]
        return False

    def num_children(self):
        if not self.active.IsValid() or self.active.GetTypeName() == "string":
            return 0
        return self.active.GetNumChildren()

    def has_children(self):
        return self.num_children() > 0

    def get_child_index(self, name):
        return self.active.GetIndexOfChildWithName(name)

    def get_child_at_index(self, index):
        return self.active.GetChildAtIndex(index)


def __lldb_init_module(debugger, _):
    name = __name__
    for command in (
        "type summary add --python-function " + name + ".show_string --category mero string",
        "type summary add --expand --no-value --python-function " + name + r'.show_array --category mero --regex "^.*\[\]( \*)?$"',
        "type synthetic add --python-class " + name + r'.ArrayChildren --category mero --regex "^.*\[\]( \*)?$"',
        "type summary add --expand --python-function "
        + name
        + ".show_union --category mero --recognizer-function "
        + name
        + ".is_union",
        "type synthetic add --python-class "
        + name
        + ".UnionChildren --category mero --recognizer-function "
        + name
        + ".is_union",
        "type category enable mero",
    ):
        debugger.HandleCommand(command)
