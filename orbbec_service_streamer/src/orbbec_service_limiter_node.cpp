#include "orbbec_service_limiter/orbbec_service_limiter_node.hpp"
#include <rclcpp/rclcpp.hpp>

namespace orbbec_service_limiter
{
    using namespace std::chrono_literals;

    OrbbecServiceLimiterNode::OrbbecServiceLimiterNode()
      : Servicelimiter<CameraTrigger>(std::bind(&OrbbecServiceLimiterNode::is_old_response_sufficient, this,
                                                std::placeholders::_1, std::placeholders::_2))
    {
        auto max_image_age_desc = rcl_interfaces::msg::ParameterDescriptor();
        max_image_age_desc.description = "Maximum age of old camera frame that can be re-used";
        declare_parameter<double>("max_image_age_s", max_image_age_desc);
        max_image_age_s_ = get_parameter("max_image_age_s").as_double();
    }

    bool OrbbecServiceLimiterNode::is_old_response_sufficient(
        [[maybe_unused]] const CameraTrigger::Request::ConstSharedPtr& current_request,
        const ServiceInteraction<CameraTrigger>& prior_interaction) const
    {
        // if previous interaction failed, try again
        if(!prior_interaction.response->success) {
            return false;
        }

        // requests are always empty-- thus compatiable-- so we just cap the age
        return now() - prior_interaction.time < (max_image_age_s_ * 1s);
    }

}// namespace orbbec_service_limiter

int main(int argc, char* argv[])
{
    rclcpp::init(argc, argv);
    rclcpp::executors::MultiThreadedExecutor exec;
    const auto node = std::make_shared<orbbec_service_limiter::OrbbecServiceLimiterNode>();
    exec.add_node(node);
    exec.add_callback_group(node->service_callback_group_, node->get_node_base_interface());
    exec.spin();
    rclcpp::shutdown();
    return 0;
}