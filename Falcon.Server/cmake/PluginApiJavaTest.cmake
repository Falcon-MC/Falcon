# The Java half of the plugin api: its jar from the sources of the pinned PluginAPI, and the plugin of the tests, laid
# out as a plugins folder in `output`. Needs no Maven.
function(falcon_plugin_api_java_plugins target api output)
    get_filename_component(jdk "${Java_JAVAC_EXECUTABLE}" REALPATH)
    get_filename_component(jdk "${jdk}" DIRECTORY)
    set(header "${api}/native/include/falcon/falcon_api.h")
    set(version)
    foreach(part MAJOR MINOR PATCH)
        file(STRINGS "${header}" line REGEX "^#define FALCON_API_VERSION_${part} ")
        string(REGEX REPLACE "^.* " "" number "${line}")
        list(APPEND version "${number}")
    endforeach()
    list(JOIN version "." version)
    set(generator "${api}/java/tools/BindingGenerator.java")
    set(plugin "${CMAKE_CURRENT_SOURCE_DIR}/tests/PluginApi/java")
    set(work "${output}-classes")
    set(api_jar "${output}/.java/falcon-plugin-api-${version}.jar")
    set(plugin_jar "${output}/SurfaceJava/SurfaceJava.jar")
    file(GLOB_RECURSE api_sources CONFIGURE_DEPENDS "${api}/java/src/main/java/*.java")
    file(GLOB_RECURSE plugin_sources CONFIGURE_DEPENDS "${plugin}/*.java")
    string(REPLACE ";" "\n" api_list "${api_sources}")
    file(WRITE "${work}/api-sources.txt" "${api_list}\n")

    add_custom_command(OUTPUT "${api_jar}"
            COMMAND "${CMAKE_COMMAND}" -E rm -rf "${work}/generated" "${work}/api"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${work}/api" "${output}/.java"
            COMMAND "${jdk}/java" "${generator}" "${header}" "${work}/generated" "${version}"
            COMMAND "${jdk}/javac" --release 22 -encoding UTF-8 -parameters -nowarn -d "${work}/api"
            "@${work}/api-sources.txt" "${work}/generated/falcon/api/internal/FalconAbi.java"
            "${work}/generated/falcon/api/internal/NativeApi.java"
            COMMAND "${jdk}/jar" --create --file "${api_jar}" -C "${work}/api" .
            DEPENDS "${header}" "${generator}" ${api_sources}
            COMMENT "Building the Java plugin API"
            VERBATIM)
    add_custom_command(OUTPUT "${plugin_jar}"
            COMMAND "${CMAKE_COMMAND}" -E rm -rf "${work}/plugin"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${work}/plugin" "${output}/SurfaceJava"
            COMMAND "${jdk}/javac" --release 22 -encoding UTF-8 -parameters -cp "${api_jar}" -d "${work}/plugin"
            ${plugin_sources}
            COMMAND "${jdk}/jar" --create --file "${plugin_jar}" -C "${work}/plugin" .
            COMMAND "${CMAKE_COMMAND}" -E copy "${plugin}/plugin.json" "${output}/SurfaceJava/plugin.json"
            DEPENDS "${api_jar}" "${plugin}/plugin.json" ${plugin_sources}
            COMMENT "Building the Java plugin of the tests"
            VERBATIM)
    target_sources(${target} PRIVATE "${api_jar}" "${plugin_jar}")
endfunction()
