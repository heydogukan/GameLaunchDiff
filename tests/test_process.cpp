// Benign short-lived process used only by CI to simulate a game launch.
#include <chrono>
#include <thread>
int main() {
    std::this_thread::sleep_for(std::chrono::seconds(60));
}
