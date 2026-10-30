#include "HidKeyboardParser.h"

namespace {
struct Globals {
  uint32_t page, size, count;
  int32_t logical_min;
  uint8_t id;
};
uint32_t fullUsage(uint32_t value, uint32_t page) {
  return value > 0xffff ? value : (page << 16) | value;
}
uint32_t readBits(const uint8_t *data, uint16_t offset, uint8_t size) {
  uint32_t value = 0;
  for (uint8_t bit = 0; bit < size; ++bit) {
    if (data[(offset + bit) / 8] & (1u << ((offset + bit) % 8))) value |= 1u << bit;
  }
  return value;
}
}

bool HidKeyboardParser::parse(const uint8_t *descriptor, size_t length) {
  field_count = 0;
  layout_count = 0;
  Globals global = {};
  Globals stack[4];
  uint8_t depth = 0;
  uint32_t usages[32], usage_min = 0, usage_max = 0;
  uint8_t usage_count = 0;
  bool have_range = false;

  for (size_t pos = 0; pos < length;) {
    uint8_t prefix = descriptor[pos++];
    if (prefix == 0xfe) {
      if (pos + 2 > length) return false;
      uint8_t size = descriptor[pos];
      pos += 2;
      if (pos + size > length) return false;
      pos += size;
      continue;
    }
    uint8_t size = prefix & 3;
    if (size == 3) size = 4;
    if (pos + size > length) return false;
    uint32_t value = 0;
    for (uint8_t i = 0; i < size; ++i) value |= uint32_t(descriptor[pos++]) << (8 * i);
    uint8_t type = (prefix >> 2) & 3;
    uint8_t tag = prefix >> 4;
    if (type == 1) {
      switch (tag) {
        case 0: global.page = value; break;
        case 1:
          global.logical_min = int32_t(value);
          if (size && size < 4 && (value & (1u << (size * 8 - 1)))) {
            global.logical_min = int32_t(value | (~uint32_t(0) << (size * 8)));
          }
          break;
        case 7: global.size = value; break;
        case 8:
          if (!value || value > 255) return false;
          global.id = uint8_t(value);
          break;
        case 9: global.count = value; break;
        case 10:
          if (depth == 4) return false;
          stack[depth++] = global;
          break;
        case 11:
          if (!depth) return false;
          global = stack[--depth];
          break;
      }
    } else if (type == 2) {
      if (tag == 0) {
        if (usage_count == 32) return false;
        usages[usage_count++] = fullUsage(value, global.page);
      } else if (tag == 1) {
        usage_min = fullUsage(value, global.page);
        have_range = true;
      } else if (tag == 2) {
        usage_max = fullUsage(value, global.page);
      }
    } else if (type == 0) {
      if (tag == 8) { // Input: other main items have independent bit offsets.
        Layout *layout = nullptr;
        for (uint8_t i = 0; i < layout_count; ++i) {
          if (layouts[i].id == global.id) layout = &layouts[i];
        }
        if (!layout) {
          if (layout_count == 16) return false;
          layout = &layouts[layout_count++];
          *layout = {global.id, 0, false};
        }
        if (global.size > 32 || global.count > 512 ||
            global.size * global.count > 4096u - layout->bits) return false;
        if (!(value & 1) && global.size && global.count) {
          bool variable = value & 2;
          if (!variable && usage_count) {
            // Array usage lists are supported only when they form a range.
            usage_min = usages[0];
            usage_max = usages[usage_count - 1];
            have_range = true;
            for (uint8_t i = 1; i < usage_count; ++i) {
              if (usages[i] != usages[0] + i) return false;
            }
          }
          uint32_t elements = variable ? global.count : 1;
          for (uint32_t i = 0; i < elements; ++i) {
            uint32_t first = 0, last = 0;
            if (variable) {
              if (usage_count) first = usages[i < usage_count ? i : usage_count - 1];
              else if (have_range && usage_max >= usage_min) {
                first = usage_min + (i < usage_max - usage_min ? i : usage_max - usage_min);
              }
              last = first;
            } else if (have_range) {
              first = usage_min;
              last = usage_max;
            }
            if ((first >> 16) != 7 || (last >> 16) != 7) continue;
            if (global.size > 16 || field_count == 256 || last < first) return false;
            Field &field = fields[field_count++];
            field = {uint16_t(layout->bits + i * global.size),
                     uint16_t(variable ? 1 : global.count), uint16_t(first), uint16_t(last),
                     global.logical_min, global.id, uint8_t(global.size), variable};
            layout->keyboard = true;
          }
        }
        layout->bits += uint16_t(global.size * global.count);
      }
      // Local usages apply to only the following main item.
      usage_count = 0;
      have_range = false;
      usage_min = usage_max = 0;
    }
  }
  return field_count != 0;
}

bool HidKeyboardParser::hasKeyboardReport(uint8_t id) const {
  for (uint8_t i = 0; i < layout_count; ++i) {
    if (layouts[i].id == id && layouts[i].keyboard) return true;
  }
  return false;
}

bool HidKeyboardParser::decode(uint8_t id, const uint8_t *data, size_t length,
                               KeyboardState &state) const {
  bool found = false;
  for (uint8_t i = 0; i < layout_count; ++i) {
    if (layouts[i].id != id || !layouts[i].keyboard) continue;
    if (length < (layouts[i].bits + 7u) / 8u) return false;
    found = true;
  }
  if (!found) return false;
  state.clear();
  for (uint16_t i = 0; i < field_count; ++i) {
    const Field &field = fields[i];
    if (field.id != id) continue;
    for (uint16_t j = 0; j < field.count; ++j) {
      uint32_t value = readBits(data, field.offset + j * field.size, field.size);
      if (field.variable) {
        if (value) state.press(field.usage_min);
      } else {
        int32_t logical = int32_t(value);
        if (field.logical_min < 0 && (value & (1u << (field.size - 1)))) {
          logical = int32_t(value | (~uint32_t(0) << field.size));
        }
        int32_t mapped = logical - field.logical_min + field.usage_min;
        if (mapped >= field.usage_min && mapped <= field.usage_max) state.press(uint16_t(mapped));
      }
    }
  }
  return true;
}
