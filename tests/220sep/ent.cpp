#include "ent.hpp"
#include "box.hpp"
extern int g_dead;                             // defined in main.cpp
namespace sep {
Ent::Ent(int x, int y) : p_(x, y) {}
Ent::~Ent() { g_dead++; }
Bat::Bat(int x, int y) : Ent(x, y), t_(0) {}
int Bat::kind() const { return 1; }
void Bat::update(const Vec2 &pl) { p_ = p_ + Vec2(1, 0); t_++; if (p_ == pl) t_ += 100; }
Box::Box() { for (int i = 0; i < 4; i++) s_[i] = nullptr; }
Box::~Box() { for (int i = 0; i < 4; i++) delete s_[i]; }
void Box::add(Ent *e) { for (int i = 0; i < 4; i++) if (!s_[i]) { s_[i] = e; return; } }
void Box::update(const Vec2 &pl) { for (int i = 0; i < 4; i++) if (s_[i]) s_[i]->update(pl); }
int Box::sum() const {
    int s = 0;
    for (int i = 0; i < 4; i++) if (s_[i]) { Vec2 q = s_[i]->pos(); s += q.sum() * 10 + s_[i]->kind(); }
    return s;
}
}
