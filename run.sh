target="$1"
shift
g++ -Wall -Wextra -std=c++20 -g -O2 "$target.cpp" -o "./build/$target"
chmod u+x "./build/$target"
./build/$target "$@"