
cmake_minimum_required(VERSION 3.5)
project(orbbec_service_streamer)

set(CMAKE_CXX_STANDARD 14)

find_package(rclcpp REQUIRED)
find_package(rclcpp_components REQUIRED)
find_package(sensor_msgs REQUIRED)
find_package(tf2_ros REQUIRED)
find_package(image_transport REQUIRED)
find_package(cv_bridge REQUIRED)
find_package(Eigen3 REQUIRED NO_MODULE)
find_package(Threads REQUIRED)
find_package(OpenCV REQUIRED COMPONENTS core calib3d)
find_package(lifecycle_msgs REQUIRED)
find_package(orbbec_camera_msgs REQUIRED)
find_package(std_srvs REQUIRED)
find_package(std_msgs REQUIRED)

include_directories(include)

add_executable(orbbec_service_streamer_node
    src/orbbec_service_streamer_node.cpp
)
ament_target_dependencies(orbbec_service_streamer_node 
    rclcpp
    rclcpp_components
    sensor_msgs
    tf2_ros
    image_transport
    lifecycle_msgs
    cv_bridge
    orbbec_camera_msgs
    std_srvs
    std_msgs
)

add_executable(orbbec_service_limiter_node
    src/orbbec_service_limiter_node.cpp
)
ament_target_dependencies(orbbec_service_limiter_node 
    rclcpp
    rclcpp_components
    sensor_msgs
    tf2_ros
    image_transport
    lifecycle_msgs
    cv_bridge
    orbbec_camera_msgs
)

install(TARGETS orbbec_service_streamer_node orbbec_service_limiter_node
    DESTINATION lib/${PROJECT_NAME}
)

install(DIRECTORY launch
    DESTINATION share/${PROJECT_NAME}
)

ament_package()
