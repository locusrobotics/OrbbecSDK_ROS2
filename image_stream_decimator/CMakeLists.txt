
cmake_minimum_required(VERSION 3.5)
project(image_stream_decimator)

set(CMAKE_CXX_STANDARD 17)

find_package(ament_cmake REQUIRED)
find_package(rclcpp REQUIRED)
find_package(sensor_msgs REQUIRED)
find_package(std_msgs REQUIRED)
find_package(cv_bridge REQUIRED)
find_package(image_transport REQUIRED)
find_package(OpenCV REQUIRED)

set(IMAGE_STREAM_DECIMATOR_USES_REQUIRED_INTERFACES OFF)
if(DEFINED image_transport_VERSION AND image_transport_VERSION VERSION_GREATER_EQUAL 6.4)
    set(IMAGE_STREAM_DECIMATOR_USES_REQUIRED_INTERFACES ON)
endif()

include_directories(include)

add_executable(image_stream_decimator_node
    src/image_stream_decimator_node.cpp
)
if(IMAGE_STREAM_DECIMATOR_USES_REQUIRED_INTERFACES)
    target_compile_definitions(image_stream_decimator_node
        PRIVATE IMAGE_STREAM_DECIMATOR_USES_REQUIRED_INTERFACES)
endif()
target_link_libraries(image_stream_decimator_node
    rclcpp::rclcpp
    ${sensor_msgs_TARGETS}
    ${std_msgs_TARGETS}
    ${OpenCV_LIBRARIES}
)
if(TARGET cv_bridge::cv_bridge AND TARGET image_transport::image_transport)
    target_link_libraries(image_stream_decimator_node
        cv_bridge::cv_bridge
        image_transport::image_transport
    )
else()
    ament_target_dependencies(image_stream_decimator_node cv_bridge image_transport)
endif()

install(TARGETS image_stream_decimator_node
    DESTINATION lib/${PROJECT_NAME}
)

install(DIRECTORY launch
    DESTINATION share/${PROJECT_NAME}
)

ament_package()
