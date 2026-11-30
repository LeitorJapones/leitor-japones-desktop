cmake_minimum_required(VERSION 3.20)

project(LeitorJapones LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

# Gera a base de comandos de compilação para o Clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Sql Network)
find_package(LibArchive REQUIRED)

add_executable(leitor-japones
    src/main.cpp
    src/database.h
    src/recorddialog.h  src/recorddialog.cpp
    src/tablepage.h
    src/readerview.h    src/readerview.cpp
    src/mainwindow.h    src/mainwindow.cpp
    src/workarchive.h   src/workarchive.cpp
)

target_link_libraries(leitor-japones PRIVATE
    Qt6::Widgets
    Qt6::Sql
    Qt6::Network
    LibArchive::LibArchive
)