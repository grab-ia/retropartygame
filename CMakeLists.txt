cmake_minimum_required(VERSION 3.16)
project(DreamCastagne LANGUAGES C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

file(GLOB CORE_SOURCES CONFIGURE_DEPENDS "src/core/*.c")
file(GLOB MINIGAME_SOURCES CONFIGURE_DEPENDS "src/minigames/*.c")
file(GLOB PC_SOURCES CONFIGURE_DEPENDS "src/platform/pc/*.c")

find_package(OpenGL REQUIRED)
find_package(SDL2 REQUIRED)

add_executable(dreamcastagne
    ${CORE_SOURCES}
    ${MINIGAME_SOURCES}
    ${PC_SOURCES}
)

target_include_directories(dreamcastagne PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
if(TARGET SDL2::SDL2)
    target_link_libraries(dreamcastagne PRIVATE SDL2::SDL2 OpenGL::GL)
else()
    target_include_directories(dreamcastagne PRIVATE ${SDL2_INCLUDE_DIRS})
    target_link_libraries(dreamcastagne PRIVATE ${SDL2_LIBRARIES} OpenGL::GL)
endif()

if(UNIX)
    target_link_libraries(dreamcastagne PRIVATE m)
endif()

if(MSVC)
    target_compile_options(dreamcastagne PRIVATE /W4)
else()
    target_compile_options(dreamcastagne PRIVATE -Wall -Wextra -Werror)
endif()
