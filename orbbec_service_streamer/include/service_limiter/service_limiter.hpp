#ifndef ORBBEC_SERVICE_STREAMER_SERVICE_LIMITER_HPP
#define ORBBEC_SERVICE_STREAMER_SERVICE_LIMITER_HPP

#include <atomic>
#include <chrono>
#include <cmath>
#include <functional>
#include <future>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <rclcpp/rclcpp.hpp>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

namespace service_limiter
{
    class ScopeExit {
    public:
        explicit ScopeExit(std::function<void()> callback) : callback_(std::move(callback)) {}

        ~ScopeExit() { callback_(); }

    private:
        std::function<void()> callback_;
    };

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
        /** @brief Receipt timestamps for calculating cache expiry. */
        rclcpp::Time received_at_ros;
        std::chrono::steady_clock::time_point received_at_steady;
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
            std::function<bool(const RequestCPtr&, const ServiceInteraction<TService>&)> is_old_response_sufficient,
            const rclcpp::NodeOptions& node_options = rclcpp::NodeOptions());

        void add_service_callback_group(rclcpp::Executor& executor);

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
        rclcpp::CallbackGroup::SharedPtr client_callback_group_;
        /**
        * @brief The new service we are publishing
        *
        */
        typename rclcpp::Service<TService>::SharedPtr service_;
        rclcpp::CallbackGroup::SharedPtr service_callback_group_;

        /**
         * @brief Timeout for internal service call
         *
         */
        double service_timeout_s_;
        bool verbose_logging_;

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
        std::function<bool(const RequestCPtr&, const ServiceInteraction<TService>&)> is_old_response_sufficient,
        const rclcpp::NodeOptions& node_options)
      : Node("service_limiter_node", node_options), is_old_response_sufficient_(std::move(is_old_response_sufficient))
    {
        auto service_timeout_desc = rcl_interfaces::msg::ParameterDescriptor();
        service_timeout_desc.description = "Maximum amount of time to wait for service";
        service_timeout_desc.read_only = true;
        rcl_interfaces::msg::FloatingPointRange service_timeout_range;
        service_timeout_range.from_value = std::numeric_limits<double>::min();
        service_timeout_range.to_value = std::numeric_limits<double>::max();
        service_timeout_range.step = 0.0;
        service_timeout_desc.floating_point_range.push_back(service_timeout_range);
        service_timeout_s_ = declare_parameter<double>("service_timeout_s", 0.1, service_timeout_desc);
        if(!std::isfinite(service_timeout_s_) || service_timeout_s_ <= 0.0) {
            throw std::invalid_argument("service_timeout_s must be finite and positive");
        }

        auto verbose_logging_desc = rcl_interfaces::msg::ParameterDescriptor();
        verbose_logging_desc.description = "Enable verbose service limiter logging";
        verbose_logging_desc.read_only = true;
        verbose_logging_ = declare_parameter<bool>("verbose_logging", false, verbose_logging_desc);

        client_callback_group_ = create_callback_group(rclcpp::CallbackGroupType::Reentrant, true);
        client_ = create_client<TService>("input_service", rclcpp::ServicesQoS(), client_callback_group_);

        if(verbose_logging_) {
            RCLCPP_DEBUG(get_logger(), "Service timeout: %.0f ms", service_timeout_s_ * 1000.0);
        }

        service_callback_group_ = create_callback_group(rclcpp::CallbackGroupType::MutuallyExclusive, false);
        service_ = create_service<TService>(
            "output_service",
            [this](const RequestPtr& request, ResponsePtr response) { this->service_trigger_callback(request, response); },
            rclcpp::ServicesQoS(), service_callback_group_);
    }

    template<class TService>
    void ServiceLimiter<TService>::add_service_callback_group(rclcpp::Executor& executor)
    {
        executor.add_callback_group(service_callback_group_, get_node_base_interface());
    }

    template<class TService>
    void ServiceLimiter<TService>::service_trigger_callback(const RequestPtr& request,
                                                            ResponsePtr response)
    {
        const int active = active_service_callbacks_.fetch_add(1) + 1;
        if(verbose_logging_) {
            RCLCPP_DEBUG(get_logger(), "service_trigger_callback ENTER on thread %s (active_callbacks=%d)",
                         thread_id_str().c_str(), active);
        }
        const ScopeExit decrement_active_callbacks([this]() {
            const int remaining = active_service_callbacks_.fetch_sub(1) - 1;
            if(verbose_logging_) {
                RCLCPP_DEBUG(get_logger(), "service_trigger_callback EXIT on thread %s (active_callbacks=%d)",
                             thread_id_str().c_str(), remaining);
            }
        });

        try {
            const auto maybe_response = get_response(request);
            if(maybe_response) {
                *response = *(maybe_response->response);
                return;
            }

            response->success = false;
            response->message = "Failed to communicate with service";
        }
        catch(const std::exception& exception) {
            RCLCPP_WARN(get_logger(), "Service request failed: %s", exception.what());
            response->success = false;
            response->message = "Service request failed";
        }
        catch(...) {
            RCLCPP_WARN(get_logger(), "Service request failed with an unknown exception");
            response->success = false;
            response->message = "Service request failed";
        }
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

        auto future = promise->get_future();
        const auto logger = get_logger();
        const bool verbose_logging = verbose_logging_;

        try {
            const auto request_id = client_->async_send_request(
                request, [logger, promise, timed_out, verbose_logging](std::shared_future<ResponsePtr> future_response) {
                    if(timed_out->load()) {
                        if(verbose_logging) {
                            RCLCPP_DEBUG(logger, "Discarding client response received after limiter timeout");
                        }
                        return;
                    }
                    try {
                        promise->set_value(future_response.get());
                    }
                    catch(...) {
                        try {
                            promise->set_exception(std::current_exception());
                        }
                        catch(const std::future_error&) {
                        }
                    }
                });

            const auto status = future.wait_for(std::chrono::duration<double>(service_timeout_s_));
            if(status != std::future_status::ready) {
                timed_out->store(true);
                client_->remove_pending_request(request_id);
                RCLCPP_WARN(logger, "Timed out waiting %.0f ms for upstream service response", service_timeout_s_ * 1000.0);
                return true;
            }

            const ResponsePtr client_response = future.get();
            const auto received_at_steady = std::chrono::steady_clock::now();
            const auto received_at_ros = now();
            const std::lock_guard<std::mutex> lock(most_recent_interaction_mutex_);
            most_recent_interaction_ = {request, client_response, received_at_ros, received_at_steady};
            return false;
        }
        catch(const std::exception& exception) {
            RCLCPP_WARN(logger, "Upstream service request failed: %s", exception.what());
            return true;
        }
        catch(...) {
            RCLCPP_WARN(logger, "Upstream service request failed with an unknown exception");
            return true;
        }
    }

    template<class TService>
    std::optional<ServiceInteraction<TService>> ServiceLimiter<TService>::try_reuse_response(const RequestPtr& request)
    {
        // if our previous communication failed, always try to get new data
        if(communication_error_.load()) {
            return std::nullopt;
        }

        const std::lock_guard<std::mutex> lock(most_recent_interaction_mutex_);
        if(is_old_response_sufficient_(request, most_recent_interaction_)) {
            return most_recent_interaction_;
        }
        return std::nullopt;
    }

    template<class TService>
    std::optional<ServiceInteraction<TService>> ServiceLimiter<TService>::get_response(const RequestPtr& request)
    {
        const int request_id = request_counter_.fetch_add(1);
        if(verbose_logging_) {
            RCLCPP_DEBUG(get_logger(), "Received request %d on thread %s", request_id, thread_id_str().c_str());
        }
        const auto maybe_response = try_reuse_response(request);
        if(maybe_response.has_value()) {
            if(verbose_logging_) {
                RCLCPP_DEBUG(get_logger(), "[%d] Using old response", request_id);
            }
            return maybe_response;
        }
        if(verbose_logging_) {
            RCLCPP_DEBUG(get_logger(), "[%d] Old response insufficient (comm_error=%s)", request_id,
                         communication_error_.load() ? "true" : "false");
        }

        communication_error_.store(force_service_interaction(request));
        if(communication_error_.load()) {
            return std::nullopt;
        }

        const std::lock_guard<std::mutex> interaction_lock(most_recent_interaction_mutex_);
        return most_recent_interaction_;
    }
}// namespace service_limiter

#endif// ORBBEC_SERVICE_STREAMER_SERVICE_LIMITER_HPP
