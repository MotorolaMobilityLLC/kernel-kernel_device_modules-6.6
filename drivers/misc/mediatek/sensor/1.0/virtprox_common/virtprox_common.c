#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>

#include <linux/notifier.h>

static BLOCKING_NOTIFIER_HEAD(prox_chain_list);
int prox_register_notifier(struct notifier_block *nb)
{
        return blocking_notifier_chain_register(&prox_chain_list, nb);
}
EXPORT_SYMBOL(prox_register_notifier);
int prox_unregister_notifier(struct notifier_block *nb)
{
        if (nb == NULL) {
                pr_err("%s nb NULL error\n", __func__);
                return -1;
        }

        return blocking_notifier_chain_unregister(&prox_chain_list, nb);
}
EXPORT_SYMBOL(prox_unregister_notifier);
int prox_notifier_call(int prox_state)
{
	return blocking_notifier_call_chain(&prox_chain_list, prox_state, NULL);
}
EXPORT_SYMBOL(prox_notifier_call);

static int (*virtprox_enable_request)(int);
void register_virtprox_enable_request(int (*enable_func)(int))
{
	pr_info("[%s] request virtprox_enable function\n", __func__);
	virtprox_enable_request = enable_func;
}
EXPORT_SYMBOL(register_virtprox_enable_request);
int virtprox_enable(int enable)
{
	int ret = 0;

	pr_info("[%s] enter TUI+\n", __func__);
	if (virtprox_enable_request != NULL) {
		virtprox_enable_request(enable);
		pr_info("[%s] virtprox_enable func request success\n", __func__);
	}
	pr_info("[%s] enter TUI-\n", __func__);
	return ret;
}
EXPORT_SYMBOL(virtprox_enable);

static int __init mt_soc_virtprox_common_init(void)
{
	int ret = 0;

	pr_info("%s call\n", __func__);
	return ret;
}
module_init(mt_soc_virtprox_common_init);

static void __exit mt_soc_virtprox_common_exit(void)
{
}
module_exit(mt_soc_virtprox_common_exit);

MODULE_DESCRIPTION("virtprox common");
MODULE_AUTHOR("ontim");
MODULE_LICENSE("GPL");
