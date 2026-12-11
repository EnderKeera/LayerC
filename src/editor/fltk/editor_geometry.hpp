#pragma once


namespace layerc::editor {
// FLTK logical coordinates, relative to the owning native window. Exporters
// still clip ancestors and convert to the requested device coordinate space.
struct EditorBounds {
  int x{}, y{}, width{}, height{};
  [[nodiscard]] bool contains(int px, int py) const {
    return px >= x && py >= y && px - x < width && py - y < height;
  }
};

} // namespace layerc::editor
