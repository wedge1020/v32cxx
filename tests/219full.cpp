// The SDK's malloc runs out under the default --alloc=malloc: `new` must stop
// with a message, not hand back a bad pointer. tests/new_full.sh builds it as
// standard C with a malloc that fails after a few calls, and checks the exit
// status (1) and the message; "survived" must never print.
#include <vector>

int test_errors = -1;

class Blob {
public:
    int words[8];
    Blob() { words[0] = 1; }
};

int main(void)
{
    std::vector<int> v;
    v.push_back(1);
    for (int i = 0; i < 100; i++) {
        Blob *b = new Blob;
        b->words[1] = i;
    }
    test_errors = 0;
    return 0;
}
