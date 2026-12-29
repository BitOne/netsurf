#include <mutex>

/** Makes the compiler produce std::call_once with thread data access that
    works behind fs. The copy inside ICU does not. */
void kos_call_once(std::once_flag &flag, void (&function)())
{
	std::call_once(flag, function);
}

/** Takes the place of abort(). The one of the JavaScript engine calls itself
    without end on KolibriOS. This ends the program with a report. */
extern "C" [[noreturn]] void __wrap_abort(void)
{
	__builtin_trap();
}
