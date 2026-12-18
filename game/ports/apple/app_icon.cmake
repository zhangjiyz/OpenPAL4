# Use the same artwork as the Android launcher. Only generated files go in the build tree.
function(pal4_add_app_icon target)
    set(source "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../android/app/src/main/res/drawable-xxxhdpi/ic_launcher_photo.png")
    set(dir "${CMAKE_CURRENT_BINARY_DIR}/app-icon")
    if(IOS)
        set(catalog "${dir}/Icons.xcassets")
        set(iconset "${catalog}/AppIcon.appiconset")
        file(MAKE_DIRECTORY "${iconset}")
        file(CONFIGURE OUTPUT "${iconset}/Contents.json" CONTENT [=[
{
  "images": [{"filename":"OpenPAL4.png","idiom":"universal","platform":"ios","size":"1024x1024"}],
  "info": {"author":"xcode","version":1}
}
]=])
        set(icons "${dir}/Assets.car" "${dir}/AppIcon60x60@2x.png" "${dir}/AppIcon76x76@2x~ipad.png")
        add_custom_command(OUTPUT ${icons}
            COMMAND /usr/bin/sips -z 1024 1024 "${source}" --out "${iconset}/OpenPAL4.png"
            COMMAND /usr/bin/xcrun actool "${catalog}" --compile "${dir}"
                --platform iphoneos --target-device iphone --target-device ipad
                --minimum-deployment-target "${CMAKE_OSX_DEPLOYMENT_TARGET}" --app-icon AppIcon
                --output-partial-info-plist "${dir}/IconInfo.plist"
            DEPENDS "${source}" "${iconset}/Contents.json" VERBATIM)
    else()
        set(iconset "${dir}/OpenPAL4.iconset")
        file(MAKE_DIRECTORY "${iconset}")
        set(images "")
        foreach(size 16 32 128 256 512)
            math(EXPR retina "2 * ${size}")
            set(normal "${iconset}/icon_${size}x${size}.png")
            set(double "${iconset}/icon_${size}x${size}@2x.png")
            add_custom_command(OUTPUT "${normal}" "${double}"
                COMMAND /usr/bin/sips -z ${size} ${size} "${source}" --out "${normal}"
                COMMAND /usr/bin/sips -z ${retina} ${retina} "${source}" --out "${double}"
                DEPENDS "${source}" VERBATIM)
            list(APPEND images "${normal}" "${double}")
        endforeach()
        set(icons "${dir}/OpenPAL4.icns")
        add_custom_command(OUTPUT "${icons}"
            COMMAND /usr/bin/iconutil -c icns "${iconset}" -o "${icons}"
            DEPENDS ${images} VERBATIM)
        set_target_properties(${target} PROPERTIES MACOSX_BUNDLE_ICON_FILE OpenPAL4.icns)
    endif()
    set_source_files_properties(${icons} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(${target} PRIVATE ${icons})
endfunction()
