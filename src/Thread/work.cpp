#include "Thread/work.hpp"

#include <utility>

namespace Northrend {

Work::Work(WorkPriority priority, Function function) : priority(priority), function(std::move(function)) {}

void Work::cancel() noexcept {
	Function cancelledFunction;

	{
		const std::scoped_lock lock(this->mutex);

		if (this->status == Status::finished) {
			return;
		}

		this->stopSource.request_stop();

		if (this->status != Status::queued) {
			return;
		}

		cancelledFunction = std::move(this->function);
		this->status = Status::cancelling;
	}

	cancelledFunction = {};

	{
		const std::scoped_lock lock(this->mutex);
		this->status = Status::finished;
	}

	this->wake.notify_all();
}

bool Work::ready() const noexcept {
	const std::scoped_lock lock(this->mutex);
	return this->status == Status::finished;
}

void Work::wait() const {
	std::unique_lock lock(this->mutex);
	this->wake.wait(lock, [this] { return this->status == Status::finished; });

	if (this->failure) {
		std::rethrow_exception(this->failure);
	}
}

bool Work::queued() const noexcept {
	const std::scoped_lock lock(this->mutex);
	return this->status == Status::queued;
}

void Work::execute() noexcept {
	Function currentFunction;

	{
		const std::scoped_lock lock(this->mutex);

		if (this->status != Status::queued) {
			return;
		}

		currentFunction = std::move(this->function);
		this->status = Status::running;
	}

	std::exception_ptr currentFailure;

	try {
		currentFunction(this->stopSource.get_token());
	} catch (...) {
		currentFailure = std::current_exception();
	}

	currentFunction = {};

	{
		const std::scoped_lock lock(this->mutex);
		this->failure = currentFailure;
		this->status = Status::finished;
	}

	this->wake.notify_all();
}

void stop_work(std::shared_ptr<Work>& work) noexcept {
	if (!work) {
		return;
	}

	work->cancel();

	try {
		work->wait();
	} catch (...) {
	}

	work.reset();
}

}
