#ifndef ORBBEC_SERVICE_STREAMER_SERVICE_LIMITER_HPP
#define ORBBEC_SERVICE_STREAMER_SERVICE_LIMITER_HPP

#include <functional>
#include <memory.h>
#include <rclcpp/rclcpp.hpp>
#include <sstream>
#include <thread>

namespace service_limiter
{
    using namespace std::chrono_literals;

    inline std::string thread_id_str()
    {
        std::ostringstream oss;
        oss << std::this_thread::get_id();
        return oss.str();
    }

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
        std::atomic<int> active_service_callbacks_{0};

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

        RCLCPP_WARN(get_logger(), "hardware_concurrency = %u", std::thread::hardware_concurrency());

        client_ = create_client<TService>("input_service");

        RCLCPP_WARN(get_logger(), "Service timeout: %.0f ms", service_timeout_s_ * 1000.0);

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
        int active = active_service_callbacks_.fetch_add(1) + 1;
        RCLCPP_WARN(get_logger(), "service_trigger_callback ENTER on thread %s (active_callbacks=%d)",
                    thread_id_str().c_str(), active);

        std::optional<ServiceInteraction<TService>> maybe_response = get_response(request);

        active = active_service_callbacks_.fetch_sub(1) - 1;
        RCLCPP_WARN(get_logger(), "service_trigger_callback EXIT on thread %s (active_callbacks=%d)",
                    thread_id_str().c_str(), active);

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
        auto timed_out = std::make_shared<std::atomic<bool>>(false);

        auto send_time_steady = std::chrono::steady_clock::now();
        auto send_time_ros = now();
        RCLCPP_WARN(get_logger(), "[force] Sending async request on thread %s at ROS time %f (active_callbacks=%d)",
                    thread_id_str().c_str(), send_time_ros.seconds(), active_service_callbacks_.load());

        const auto request_id =
            client_->async_send_request(request, [this, promise, timed_out, send_time_steady](std::shared_future<ResponsePtr> future_response) {
                auto elapsed_ms = std::chrono::duration<double, std::milli>(
                                      std::chrono::steady_clock::now() - send_time_steady)
                                      .count();
                bool was_timed_out = timed_out->load();
                RCLCPP_WARN(get_logger(),
                            "[force] Client callback fired on thread %s, %.1f ms after send, timed_out=%s (active_callbacks=%d)",
                            thread_id_str().c_str(), elapsed_ms,
                            was_timed_out ? "YES" : "no",
                            active_service_callbacks_.load());
                if(was_timed_out) {
                    // Promise is already abandoned, don't set it
                    RCLCPP_WARN(get_logger(), "[force] Callback arrived AFTER timeout — response was discarded");
                    return;
                }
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
        auto wait_start = std::chrono::steady_clock::now();
        auto status = future.wait_for(1s * service_timeout_s_);
        auto wait_elapsed_ms = std::chrono::duration<double, std::milli>(
                                   std::chrono::steady_clock::now() - wait_start)
                                   .count();

        if(status != std::future_status::ready || !future.valid()) {
            timed_out->store(true);
            auto removed = client_->remove_pending_request(request_id);
            RCLCPP_WARN(get_logger(),
                        "[force] Timed out after %.1f ms (timeout=%.0f ms), remove_pending_request returned %s, thread %s",
                        wait_elapsed_ms, service_timeout_s_ * 1000.0,
                        removed ? "true" : "false",
                        thread_id_str().c_str());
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
        RCLCPP_WARN(get_logger(), "Received request %d on thread %s", request_id, thread_id_str().c_str());
        // first a quick check if we need to update anything
        auto maybe_response = try_reuse_response(request);
        if(maybe_response.has_value()) {
            RCLCPP_WARN(get_logger(), "[%d] Using old response", request_id);
            return maybe_response;
        }
        RCLCPP_WARN_STREAM(get_logger(), "[" << request_id << "] (1/2) Old response insufficient (comm_error=" << communication_error_.load() << ")");

        {
            // wait for any active request to finish
            auto mutex_wait_start = std::chrono::steady_clock::now();
            const std::lock_guard<std::mutex> client_request_lock(client_request_mutex_);
            auto mutex_wait_ms = std::chrono::duration<double, std::milli>(
                                     std::chrono::steady_clock::now() - mutex_wait_start)
                                     .count();
            RCLCPP_WARN(get_logger(), "[%d] Acquired client_request_mutex_ after %.1f ms", request_id, mutex_wait_ms);

            // see if the previous request updated the data
            auto maybe_response = try_reuse_response(request);
            if(maybe_response.has_value()) {
                RCLCPP_WARN_STREAM(get_logger(), "[" << request_id << "] (2/2) Old response sufficient");
                return maybe_response;
            }

            RCLCPP_WARN_STREAM(get_logger(), "[" << request_id << "] (2/2) Old response still insufficient, forcing interaction (comm_error=" << communication_error_.load() << ")");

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
