target="$1"
shift

extra_sources=""
if [ -f hash_table.cpp ]; then
	extra_sources="hash_table.cpp"
fi

g++ -Wall -Wextra -std=c++20 -g -O2 "$target.cpp" $extra_sources -o "./build/$target"
chmod u+x "./build/$target"
./build/$target "$@"