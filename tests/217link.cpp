// tests/217link.cpp -- 31: --yield-func=yield names a C++ function by its source name
void yield() {}
int ticks() { return 7; }
void spin() { for (int i = 0; i < 3; i++) { } }
int main() { spin(); return 0; }
