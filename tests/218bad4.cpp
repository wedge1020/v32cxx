#include <vector>
#include <string>
struct P { int a, b, c; };
int main(){ std::vector<P> v; v.push_back({1,2,3}); std::string s = std::string("a") + "b"; return v.size(); }
