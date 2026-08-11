cmake_minimum_required(VERSION 3.21)

project(SmartDictionary VERSION 1.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOUIC OFF)

find_package(Qt6 REQUIRED COMPONENTS Concurrent Sql Widgets)
qt_standard_project_setup()

set(DICTIONARY_CORE_SOURCES
    dictionaryrepository.cpp
    dictionaryrepository.h
    dictionarytypes.h
    trie.cpp
    trie.h
)

qt_add_executable(SmartDictionary WIN32
    main.cpp
    mainwindow.cpp
    mainwindow.h
    ${DICTIONARY_CORE_SOURCES}
)
target_link_libraries(SmartDictionary PRIVATE Qt6::Concurrent Qt6::Sql Qt6::Widgets)

add_executable(dictionary_importer tools/dictionary_importer.cpp)
target_link_libraries(dictionary_importer PRIVATE Qt6::Core Qt6::Sql)

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)

    add_executable(trie_smoke_test
        tests/trie_smoke_test.cpp
        dictionarytypes.h
        trie.cpp
        trie.h
    )
    target_include_directories(trie_smoke_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME trie_smoke_test COMMAND trie_smoke_test)

    add_executable(dictionaryrepository_smoke_test
        tests/dictionaryrepository_smoke_test.cpp
        ${DICTIONARY_CORE_SOURCES}
    )
    target_include_directories(dictionaryrepository_smoke_test
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(dictionaryrepository_smoke_test PRIVATE Qt6::Core Qt6::Sql)
    add_test(NAME dictionaryrepository_smoke_test
        COMMAND dictionaryrepository_smoke_test ${CMAKE_CURRENT_SOURCE_DIR}/dictionary.db)

    qt_add_executable(mainwindow_smoke_test
        tests/mainwindow_smoke_test.cpp
        mainwindow.cpp
        mainwindow.h
        ${DICTIONARY_CORE_SOURCES}
    )
    target_include_directories(mainwindow_smoke_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(mainwindow_smoke_test
        PRIVATE Qt6::Concurrent Qt6::Sql Qt6::Test Qt6::Widgets)
    add_test(NAME mainwindow_smoke_test COMMAND mainwindow_smoke_test)
    set_tests_properties(mainwindow_smoke_test PROPERTIES
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        ENVIRONMENT
            "QT_QPA_PLATFORM=offscreen;SMART_DICTIONARY_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR};SMART_DICTIONARY_USER_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-user"
    )
endif()
