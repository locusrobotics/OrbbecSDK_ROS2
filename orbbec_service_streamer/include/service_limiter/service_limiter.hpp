#ifndef ORBBEC_SERVICE_STREAMER_SERVICE_LIMITER_HPP
#define ORBBEC_SERVICE_STREAMER_SERVICE_LIMITER_HPP

#include <functional>
#include <memory.h>
#include <rclcpp/rclcpp.hpp>

namespace service_limiter
{
    using namespace std::chrono_literals;

    template<class TService>
    struct ServiceInteraction
    {
        typename TService::Request::ConstSharedPtr request;
        typename TService::Response::ConstSharedPtr response;
        /** @brief time of interaction */
        rclcpp::Time time;
    };

    /**
 * @brief A class to filter calls to a service, re-using previous service calls when possible.
 *      Aims to be as transparent as possible.
 *
 * @tparam TService the service to filter. The service response must have success and message fields.
 */
    template<class TService>
    class ServiceLimiter : public rclcpp::Node {
    public:
        using Request = typename TService::Request;
        using RequestPtr = typename TService::Request::SharedPtr;
        using RequestCPtr = typename TService::Request::ConstSharedPtr;
        using Response = typename TService::Response;
        using ResponsePtr = typename TService::Response::SharedPtr;
        using ResponseCPtr = typename TService::Response::ConstSharedPtr;

        /**
     * @brief Construct a new Service Streamer object
     *
     * @param is_old_response_sufficient function to determine when new vs slightly stale data is required.
     *      More permissive functions will allow for fewer service calls.
     *      Will not ever be called with a null ServiceInteraction.
     */
        ServiceLimiter(
            std::function<bool(const RequestCPtr&, const ServiceInteraction<TService>&)> is_old_response_sufficient);

        rclcpp::CallbackGroup::SharedPtr service_callback_group_;

    private:
        /**
        * @brief Stores the most recent interaction with the service
        *
        * will be default initialized until communication_error_==false for the first time.
        *
        */
        ServiceInteraction<TService> most_recent_interaction_;
        std::mutex most_recent_interaction_mutex_;
        /**
        * @brief If the previous service call failed at a communication level
        *
        */
        std::atomic<bool> communication_error_{true};

        /**
        * @brief The existing service
        *
        */
        typename rclcpp::Client<TService>::SharedPtr client_;
        std::mutex client_request_mutex_;
        /**
        * @brief The new service we are publishing
        *
        */
        typename rclcpp::Service<TService>::SharedPtr service_;

        /**
         * @brief Timeout for internal service call
         *
         */
        float service_timeout_s_;

        std::atomic<int> request_counter_{0};

        /**
         * @brief External service callback
         *
         * @param request
         * @param response
         */
        void service_trigger_callback(const RequestPtr& request, ResponsePtr response);

        /**
        * @brief Performs a new service call.
        *
        * updates member variable with response where applicable
        *
        * @param request
        * @return true if the communication failed
        * @return false otherwise
        */
        bool force_service_interaction(const RequestPtr& request);

        /**
         * @brief Gets a response. Internally decides to reuse previous response or get new one.
         *
         * @param request
         * @return std::optional<ServiceInteraction<TService>> Some response, or None if there was a communication error.
         */
        std::optional<ServiceInteraction<TService>> get_response(const RequestPtr& request);

        /**
         * @brief Attempts to reuse the previous response
         *
         * @param request
         * @return std::optional<ServiceInteraction<TService>> Some response, or None if the previous response isn't compatible.
         */
        std::optional<ServiceInteraction<TService>> try_reuse_response(const RequestPtr& request);

        /**
         * @brief Function provided during initialization which determines when a old response can be re-used.
         *
         */
        std::function<bool(const RequestCPtr&, const ServiceInteraction<TService>&)> is_old_response_sufficient_;
    };

    template<class TService>
    ServiceLimiter<TService>::ServiceLimiter(
        std::function<bool(const RequestCPtr&, const ServiceInteraction<TService>&)> is_old_response_sufficient)
      : Node("service_limiter_node"), is_old_response_sufficient_(std::move(is_old_response_sufficient))
    {
        auto service_timeout_desc = rcl_interfaces::msg::ParameterDescriptor();
        service_timeout_desc.description = "Maximum amount of time to wait for service";
        declare_parameter<float>("service_timeout_s", service_timeout_desc);
        service_timeout_s_ = get_parameter_or("service_timeout_s", 0.1f);

        client_ = create_client<TService>("input_service");
        // we need to process service requests in parallel
        // automatically_add_to_executor_with_node=true doesn't seem to be working, so we need
        // to manually add this to the executor in whatever main function is used for this node
        service_callback_group_ = create_callback_group(rclcpp::CallbackGroupType::Reentrant, false);
        service_ = create_service<TService>(
            "output_service",
            [this](const RequestPtr& request, ResponsePtr response) { this->service_trigger_callback(request, response); },
            rclcpp::ServicesQoS(), service_callback_group_);
    }

    template<class TService>
    void ServiceLimiter<TService>::service_trigger_callback(const RequestPtr& request,
                                                            ResponsePtr response)
    {
        std::optional<ServiceInteraction<TService>> maybe_response = get_response(request);
        if(!maybe_response) {
            response->success = false;
            response->message = "Failed to communicate with service";
            return;
        }
        *response = *(maybe_response->response);
    }

    template<class TService>
    bool ServiceLimiter<TService>::force_service_interaction(const RequestPtr& request)
    {
        // This function combines std::promise and async_send_request in a very unfortunate way
        // in order to set a timeout on the service call. This is needed due to how ROS handles
        // service calls when already inside of a service callback (i.e. this function)
        // see https://github.com/ros2/rclcpp/issues/773

        auto promise = std::make_shared<std::promise<ResponsePtr>>();

        // Note: async_send_request specifically requires request to be RequestPtr not RequestCPtr
        const auto request_id =
            client_->async_send_request(request, [this, promise](std::shared_future<ResponsePtr> future_response) {
                try {
                    const auto client_response = future_response.get();
                    promise->set_value(client_response);
                }
                catch(const std::exception& e) {
                    promise->set_exception(std::make_exception_ptr(e));
                }
            });

        // Wait on the future set within the service callback.
        // this allows us to set a timeout and cancel the callback
        // if the service isn't responding
        auto future = promise->get_future();
        if(future.wait_for(1s * service_timeout_s_) != std::future_status::ready || !future.valid()) {
            client_->remove_pending_request(request_id);
            RCLCPP_WARN(get_logger(), "Timed out waiting for service");
            return true;
        }

        const ResponsePtr client_response = future.get();

        {
            const std::lock_guard<std::mutex> lock(most_recent_interaction_mutex_);
            most_recent_interaction_ = {request, client_response, now()};
        }
        return false;
    }

    template<class TService>
    std::optional<ServiceInteraction<TService>> ServiceLimiter<TService>::try_reuse_response(const RequestPtr& request)
    {
        // if our previous communication failed, always try to get new data
        if(communication_error_.load()) {
            return std::nullopt;
        }

        // otherwise lock the data and check with user provided function
        {
            const std::lock_guard<std::mutex> lock(most_recent_interaction_mutex_);
            if(is_old_response_sufficient_(request, most_recent_interaction_)) {
                return most_recent_interaction_;
            }
            else {
                return std::nullopt;
            }
        }
    }

    template<class TService>
    std::optional<ServiceInteraction<TService>> ServiceLimiter<TService>::get_response(const RequestPtr& request)
    {
        int request_id = request_counter_.fetch_add(1);
        RCLCPP_WARN(get_logger(), "Received request %d", request_id);
        // first a quick check if we need to update anything
        auto maybe_response = try_reuse_response(request);
        if(maybe_response.has_value()) {
            RCLCPP_WARN(get_logger(), "Using old response");
            return maybe_response;
        }
        RCLCPP_WARN_STREAM(get_logger(), "[" << request_id << "] (1/2) Old response insufficient");

        {
            // wait for any active request to finish
            const std::lock_guard<std::mutex> client_request_lock(client_request_mutex_);
            // see if the previous request updated the data
            auto maybe_response = try_reuse_response(request);
            if(maybe_response.has_value()) {
                RCLCPP_WARN_STREAM(get_logger(), "[" << request_id << "] (2/2) Old response sufficient");
                return maybe_response;
            }

            RCLCPP_WARN_STREAM(get_logger(), "[" << request_id << "] (2/2) Old response still insufficient, forcing interaction");

            // actually perform a new service interaction
            communication_error_.store(force_service_interaction(request));
            if(communication_error_.load()) {
                RCLCPP_WARN_STREAM(get_logger(), "[" << request_id << "] Service interaction failed");
                return std::nullopt;
            }
            else {
                const std::lock_guard<std::mutex> interaction_lock(most_recent_interaction_mutex_);
                RCLCPP_WARN_STREAM(get_logger(), "[" << request_id << "] Service interaction succeeded");
                return most_recent_interaction_;
            }
        }
    }
}// namespace service_limiter

#endif// ORBBEC_SERVICE_STREAMER_SERVICE_LIMITER_HPP
