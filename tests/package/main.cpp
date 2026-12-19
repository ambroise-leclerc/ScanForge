import std;
import scanforge;

// Opens a cloud through the installed library: succeeds when points come out.
int main(int argc, char** argv) {
    if (argc != 2) return std::println("usage: consumer <cloud>"), 2;
    auto cloud = scanforge::openSource(argv[1]);
    if (!cloud) return std::println("{}", cloud.error()), 1;
    std::size_t count = 0;
    for (const auto& root : (*cloud)->roots())
        if (const auto points = (*cloud)->load(root)) count += points->size();
    std::println("{} points", count);
    return count == 0 ? 1 : 0;
}
