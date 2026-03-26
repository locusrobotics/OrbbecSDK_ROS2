#ifndef ORBBEC_SERVICE_LIMITER_ORBBEC_SERVICE_LIMITER_NODE_HPP
#define ORBBEC_SERVICE_LIMITER_ORBBEC_SERVICE_LIMITER_NODE_HPP

#include "service_limiter/service_limiter.hpp"
#include <orbbec_camera_msgs/srv/camera_trigger.hpp>
#include <rclcpp/rclcpp.hpp>

namespace orbbec_service_limiter
{
    using CameraTrigger = orbbec_camera_msgs::srv::CameraTrigger;
    using service_limiter::ServiceInteraction;
    using service_limiter::ServiceLimiter;

    class OrbbecServiceLimiterNode : public ServiceLimiter<CameraTrigger> {
    public:
        OrbbecServiceLimiterNode();

    private:
        /** @brief maximum age of a frame before we need to request a new one */
        double max_image_age_s_;

        bool is_old_response_sufficient([[maybe_unused]] const CameraTrigger::Request::ConstSharedPtr& current_request,
                                        const ServiceInteraction<CameraTrigger>& prior_interaction) const;
    };
}// namespace orbbec_service_limiter

#endif// ORBBEC_SERVICE_LIMITER_ORBBEC_SERVICE_LIMITER_NODE_HPP
