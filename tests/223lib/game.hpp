#pragma once
class Tile { public: int n; Tile(); int draw(); };
class Map { public: Tile t; int draw(); int size(); };
struct Game { Map map; Map *get() { return &map; } };
class Shape { public: int k; Shape(int x); virtual int area(); virtual int sides(); };
class Square : public Shape { public: Square(int x); int area(); };
class Unused { public: Unused(); int draw(); };
namespace fx { int half(int x); int nobody(); class Spark { public: int v; int draw(); }; extern int level; }
int pick(int a);
int pick(float a);
