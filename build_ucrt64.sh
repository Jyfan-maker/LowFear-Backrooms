#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"

glfw=tools/glfw/glfw-3.4
glad=tools/glad
glm=tools/glm/glm
output=build
glfw_objects="$output/glfw"
for file in "$glfw/include/GLFW/glfw3.h" "$glad/src/glad.c" "$glm/glm/glm.hpp"; do
    if [[ ! -f "$file" ]]; then
        printf 'Missing dependency file: %s\n' "$file" >&2
        exit 1
    fi
done

mkdir -p "$glfw_objects"
sources=(
    context init input monitor platform vulkan window
    wgl_context win32_init win32_joystick win32_module win32_monitor
    win32_thread win32_time win32_window egl_context osmesa_context
    null_init null_window null_monitor null_joystick
)
objects=()
for name in "${sources[@]}"; do
    object="$glfw_objects/$name.o"
    gcc -O2 -D_GLFW_WIN32 -DUNICODE -D_UNICODE \
        -I"$glfw/src" -I"$glfw/include" -c "$glfw/src/$name.c" -o "$object"
    objects+=("$object")
done
ar rcs "$output/libglfw3.a" "${objects[@]}"
gcc -O2 -I"$glad/include" -c "$glad/src/glad.c" -o "$output/glad.o"

g++ -std=c++17 -O2 -Wall -Wextra -static src/main.cpp "$output/glad.o" \
    -Iinclude -isystem "$glad/include" -isystem "$glfw/include" -isystem "$glm" \
    "$output/libglfw3.a" -lz -lopengl32 -lgdi32 -luser32 -lkernel32 -lwinmm \
    -o "$output/Backrooms.exe"
mkdir -p "$output/shaders"
cp shaders/*.vert shaders/*.frag "$output/shaders/"
printf 'Built %s/Backrooms.exe\n' "$output"
