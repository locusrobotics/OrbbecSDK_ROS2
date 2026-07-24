#include "orbbec_service_limiter/orbbec_service_limiter_node.hpp"

#include <rclcpp/rclcpp.hpp>

int main(int argc, char* argv[])
{
    rclcpp::init(argc, argv);
    rclcpp::executors::MultiThreadedExecutor executor(rclcpp::ExecutorOptions(), 2);
    const auto node = std::make_shared<orbbec_service_limiter::OrbbecServiceLimiterNode>();
    executor.add_node(node);
    node->add_service_callback_group(executor);
    executor.spin();
    rclcpp::shutdown();
    return 0;
}
