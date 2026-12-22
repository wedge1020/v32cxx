// tests/220sep: one program in four files, each transpiled by itself (-c,
// but main.cpp) and linked as objects. See tests/separate.sh.
#ifndef VEC_HPP
#define VEC_HPP
namespace sep {
class Vec2 {
public:
    int x, y;
    Vec2();
    Vec2(int a, int b);
    Vec2 operator+(const Vec2 &o) const;
    bool operator==(const Vec2 &o) const;
    int sum() const { return x + y; }          // written in the class: each file has its own
};
}
#endif
