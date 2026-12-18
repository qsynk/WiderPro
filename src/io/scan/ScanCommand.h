#pragma once

namespace wp {
struct AppContext;
namespace scan {
    class Scanner;
    void run(const AppContext &context, Scanner &scanner);
}
}
