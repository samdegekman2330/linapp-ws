cmake_minimum_required(VERSION 3.16)
project(linapp-ws CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(PkgConfig REQUIRED)
pkg_check_modules(DEPS REQUIRED
    gtk4
    libadwaita-1
    json-glib-1.0
    gstreamer-1.0
    gstreamer-app-1.0
)

add_executable(linapp-ws src/main.cpp)

target_include_directories(linapp-ws PRIVATE ${DEPS_INCLUDE_DIRS})
target_compile_options(linapp-ws PRIVATE ${DEPS_CFLAGS_OTHER} -Wall -Wextra)
target_link_directories(linapp-ws PRIVATE ${DEPS_LIBRARY_DIRS})
target_link_libraries(linapp-ws PRIVATE ${DEPS_LIBRARIES})

install(TARGETS linapp-ws RUNTIME DESTINATION bin)
