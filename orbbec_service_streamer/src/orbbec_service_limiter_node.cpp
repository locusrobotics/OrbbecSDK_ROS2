#include "orbbec_service_limiter/orbbec_service_limiter_node.hpp"

#include <cmath>
#include <limits>
#include <rclcpp/rclcpp.hpp>
#include <stdexcept>

namespace orbbec_service_limiter
{


    OrbbecServiceLimiterNode::OrbbecServiceLimiterNode(const rclcpp::NodeOptions& node_options)
      : ServiceLimiter<CameraTrigger>(std::bind(&OrbbecServiceLimiterNode::is_old_response_sufficient, this,
                                                std::placeholders::_1, std::placeholders::_2),
                                      node_options)
    {
        auto max_image_age_desc = rcl_interfaces::msg::ParameterDescriptor();
        max_image_age_desc.description = "Maximum age of old camera frame that can be re-used";
        max_image_age_desc.read_only = true;
        rcl_interfaces::msg::FloatingPointRange max_image_age_range;
        max_image_age_range.from_value = std::numeric_limits<double>::min();
        max_image_age_range.to_value = std::numeric_limits<double>::max();
        max_image_age_range.step = 0.0;
        max_image_age_desc.floating_point_range.push_back(max_image_age_range);
        max_image_age_s_ = declare_parameter<double>("max_image_age_s", 0.5, max_image_age_desc);
        if(!std::isfinite(max_image_age_s_) || max_image_age_s_ <= 0.0) {
            throw std::invalid_argument("max_image_age_s must be finite and positive");
        }
    }

    bool OrbbecServiceLimiterNode::is_old_response_sufficient(
        [[maybe_unused]] const CameraTrigger::Request::ConstSharedPtr& current_request,
        const ServiceInteraction<CameraTrigger>& prior_interaction) const
    {
        if(!prior_interaction.response->success) {
            return false;
        }

        const auto& frame_stamp = prior_interaction.response->rgb_image.header.stamp;
        if(frame_stamp.sec == 0 && frame_stamp.nanosec == 0) {
            return false;
        }

        const rclcpp::Time frame_time(frame_stamp, get_clock()->get_clock_type());
        if(frame_time > prior_interaction.received_at_ros) {
            return false;
        }

        const auto age_at_receipt = prior_interaction.received_at_ros - frame_time;
        if(age_at_receipt >= rclcpp::Duration::from_seconds(max_image_age_s_)) {
            return false;
        }

        const auto remaining_lifetime = std::chrono::duration<double>(
            max_image_age_s_ - age_at_receipt.seconds());
        return std::chrono::steady_clock::now() - prior_interaction.received_at_steady < remaining_lifetime;
    }

}// namespace orbbec_service_limiter
