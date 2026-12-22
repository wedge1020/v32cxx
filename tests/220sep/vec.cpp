#include "vec.hpp"
namespace sep {
Vec2::Vec2() : x(0), y(0) {}
Vec2::Vec2(int a, int b) : x(a), y(b) {}
Vec2 Vec2::operator+(const Vec2 &o) const { return Vec2(x + o.x, y + o.y); }
bool Vec2::operator==(const Vec2 &o) const { return x == o.x && y == o.y; }
}
