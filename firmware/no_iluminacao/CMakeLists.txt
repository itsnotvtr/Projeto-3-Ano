cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(no_iluminacao)

target_sources(app PRIVATE
    src/main.c
    src/sensores.c
    src/rele.c
    src/rede.c
    src/teste_lampada.c
    src/diagnostico.c
)
target_compile_options(app PRIVATE -mno-text-section-literals)
