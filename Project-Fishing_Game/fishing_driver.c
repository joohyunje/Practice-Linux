#include <linux/init.h>
#include <linux/module.h>
#include <linux/types.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/errno.h>
#include <linux/uaccess.h>
#include <linux/delay.h>
#include <linux/ioport.h>
#include <linux/io.h>
#include <linux/interrupt.h>
#include <linux/platform_device.h>
#include <linux/mod_devicetable.h>
#include <linux/property.h>
#include <linux/pwm.h>
#include <linux/ktime.h>
#include <linux/wait.h>
#include <linux/jiffies.h>
#include <linux/mutex.h>
#include <linux/version.h>
#include <linux/atomic.h>
#include <linux/timer.h>

#include "my_ioctl.h"

#define DEVICE_NAME "my_fishing"
#define MAX_BUF 26

static unsigned int device_major = 120;
static unsigned int device_minor_start = 0;
static unsigned int device_minor_count = 1;
static dev_t devt;
static struct cdev *my_cdev;

static char rbuf[MAX_BUF];
static char wbuf[MAX_BUF];


#define LED_GREEN_GPIO     17
#define LED_YELLOW_GPIO    22
#define LED_RED_GPIO       23
#define LED_BITE_GPIO      24 
#define GPIO_KEY 16
#define TRIG_GPIO 27
#define GPIO_ECHO 20

/* IO_BANK0 */
#define IO_GPIOn_CTRL(n) (0x004 + (n) * 8)

/* SYS_RIO0 */
#define RIO_IN 0x0008
#define RIO_SET_OUT 0x2000
#define RIO_SET_OE  0x2004
#define RIO_CLR_OUT 0x3000
#define RIO_CLR_OE  0x3004

/* PADS_BANK0 */
#define PADS_GPIOn(n) (0x04 + (n) * 4)

static resource_size_t io_phy_base;
static resource_size_t io_phy_size;
static resource_size_t rio_phy_base;
static resource_size_t rio_phy_size;
static resource_size_t pads_phy_base;
static resource_size_t pads_phy_size;

static unsigned long io_base;
static unsigned long rio_base;
static unsigned long pads_base;

static int irq_key;
static int irq_echo;
static int irq_enabled = 0;
static atomic_t key_flag = ATOMIC_INIT(0);
static struct pwm_device *buzzer_pwm;

static DECLARE_WAIT_QUEUE_HEAD(my_waitqueue);
static int my_flag;
static int isr_count;
static int dist_us;
static int measuring;
static struct timer_list bite_timer;

static DEFINE_SPINLOCK(echo_lock);

static DEFINE_MUTEX(fishing_lock);
static bool ready;

static void led_init(int LED)
{
	iowrite32((0x1 << LED), (void  *)(rio_base + RIO_CLR_OUT));
	iowrite32((0x1 << LED), (void  *)(rio_base + RIO_SET_OE));
	iowrite32((ioread32((void  *)(io_base + IO_GPIOn_CTRL(LED))) & ~((0xf << 12) | (0x1f << 0))) | (0x5 << 0), (void  *)(io_base + IO_GPIOn_CTRL(LED)));
	iowrite32((ioread32((void  *)(pads_base + PADS_GPIOn(LED))) & ~(0x1 << 7)) | (0x1 << 6), (void  *)(pads_base + PADS_GPIOn(LED)));
}

static void led_green_on(void)
{
    iowrite32((0x1 << LED_GREEN_GPIO), (void  *)(rio_base + RIO_SET_OUT));
}

static void led_green_off(void)
{
    iowrite32((0x1 << LED_GREEN_GPIO), (void  *)(rio_base + RIO_CLR_OUT));
}

static void led_yellow_on(void)
{
    iowrite32((0x1 << LED_YELLOW_GPIO), (void  *)(rio_base + RIO_SET_OUT));
}

static void led_yellow_off(void)
{
    iowrite32((0x1 << LED_YELLOW_GPIO), (void  *)(rio_base + RIO_CLR_OUT));
}

static void led_red_on(void)
{
    iowrite32((0x1 << LED_RED_GPIO), (void  *)(rio_base + RIO_SET_OUT));
}

static void led_red_off(void)
{
    iowrite32((0x1 << LED_RED_GPIO), (void  *)(rio_base + RIO_CLR_OUT));
}
static void led_bite_on(void)
{
    iowrite32((0x1 << LED_BITE_GPIO), (void  *)(rio_base + RIO_SET_OUT));
}

static void led_bite_off(void)
{
    iowrite32((0x1 << LED_BITE_GPIO), (void  *)(rio_base + RIO_CLR_OUT));
}

static void bite_timer_handler(struct timer_list *timer)
{
	led_bite_off();
}

static void led_bite_pulse(void)
{
	timer_delete_sync(&bite_timer);

	led_bite_on();

	mod_timer(&bite_timer, jiffies + HZ * 150 / 1000);
}

static void key_interrupt_init(void)
{
	iowrite32((ioread32((void  *)(pads_base + PADS_GPIOn(GPIO_KEY))) & ~(0x3 << 2)) | (0x1 << 6), (void  *)(pads_base + PADS_GPIOn(GPIO_KEY)));
}

static void hcsr04_init(void)
{
	iowrite32((0x1 << TRIG_GPIO), (void  *)(rio_base + RIO_CLR_OUT));
	iowrite32((0x1 << TRIG_GPIO), (void  *)(rio_base + RIO_SET_OE));
	iowrite32((ioread32((void  *)(io_base + IO_GPIOn_CTRL(TRIG_GPIO))) & ~((0xf << 12) | (0x1f << 0))) | (0x5 << 0), (void  *)(io_base + IO_GPIOn_CTRL(TRIG_GPIO)));
	iowrite32((ioread32((void  *)(pads_base + PADS_GPIOn(TRIG_GPIO))) & ~(0x1 << 7)) | (0x1 << 6), (void  *)(pads_base + PADS_GPIOn(TRIG_GPIO)));
}

static void hcsr04_trig_high(void)
{
	iowrite32((0x1 << TRIG_GPIO), (void  *)(rio_base + RIO_SET_OUT));
}

static void hcsr04_trig_low(void)
{
	iowrite32((0x1 << TRIG_GPIO), (void  *)(rio_base + RIO_CLR_OUT));
}

static void hcsr04_interrupt_init(void)
{
	iowrite32((ioread32((void  *)(pads_base + PADS_GPIOn(GPIO_ECHO))) & ~(0x3 << 2)) | (0x1 << 6), (void  *)(pads_base + PADS_GPIOn(GPIO_ECHO)));
}

static int buzzer_on(int freq)
{
	struct pwm_state state;

	if(freq <= 0) {
		return -EINVAL;
	}

	pwm_init_state(buzzer_pwm, &state);
	state.period = NSEC_PER_SEC / freq;
	state.duty_cycle = state.period / 2;
	state.enabled = true;

	return pwm_apply_might_sleep(buzzer_pwm, &state);
}

static int buzzer_off(void)
{
	struct pwm_state state;

	pwm_init_state(buzzer_pwm, &state);
	state.duty_cycle = 0;
	state.enabled = false;
	return pwm_apply_might_sleep(buzzer_pwm, &state);
}

static long device_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
	int ret = 0, data;
	long wait_ret;
	unsigned long flags;

	printk("fishing: device_ioctl (minor = %d)\n", iminor(filp->f_path.dentry->d_inode));

	if(mutex_lock_interruptible(&fishing_lock)) {
		return -ERESTARTSYS;
	}

	if(!ready) {
		ret = -ENODEV;
		goto out;
	}

	switch(cmd) {
		case MY_IOCTL_CMD_ONE:
			printk("fishing: MY_IOCTL_CMD_ONE\n");
			break;

		case MY_IOCTL_CMD_TWO:
			if(copy_from_user(&data, (int __user *)arg, sizeof(int))) {
				ret = -EFAULT;
				break;
			}
			printk("fishing: MY_IOCTL_CMD_TWO(%d)\n", data);
			ret = 2;
			break;

		case MY_IOCTL_CMD_LED_GREEN_ON:
            printk("fishing: MY_IOCTL_CMD_LED_GREEN_ON\n");
            led_green_on();
            break;

        case MY_IOCTL_CMD_LED_GREEN_OFF:
            printk("fishing: MY_IOCTL_CMD_LED_GREEN_OFF\n");
            led_green_off();
            break;

        case MY_IOCTL_CMD_LED_YELLOW_ON:
            printk("fishing: MY_IOCTL_CMD_LED_YELLOW_ON\n");
            led_yellow_on();
            break;

        case MY_IOCTL_CMD_LED_YELLOW_OFF:
            printk("fishing: MY_IOCTL_CMD_LED_YELLOW_OFF\n");
            led_yellow_off();
            break;

        case MY_IOCTL_CMD_LED_RED_ON:
            printk("fishing: MY_IOCTL_CMD_LED_RED_ON\n");
            led_red_on();
            break;

        case MY_IOCTL_CMD_LED_RED_OFF:
            printk("fishing: MY_IOCTL_CMD_LED_RED_OFF\n");
            led_red_off();
            break;
        case MY_IOCTL_CMD_LED_BITE_ON:
			timer_delete_sync(&bite_timer);
            printk("fishing: MY_IOCTL_CMD_LED_BITE_ON\n");
            led_bite_on();
            break;

        case MY_IOCTL_CMD_LED_BITE_OFF:
			timer_delete_sync(&bite_timer);
            printk("fishing: MY_IOCTL_CMD_LED_BITE_OFF\n");
            led_bite_off();
            break;

        case MY_IOCTL_CMD_LED_BITE_PULSE:
            led_bite_pulse();
            break;

		case MY_IOCTL_CMD_IRQ_EN:
			if(!irq_enabled) {
				enable_irq(irq_key);
				irq_enabled = 1;
			}
			break;

		case MY_IOCTL_CMD_IRQ_DIS:
			if(irq_enabled) {
				disable_irq(irq_key);
				irq_enabled = 0;
			}
			break;
		case MY_IOCTL_CMD_GET_KEY:
			data = atomic_xchg(&key_flag,0);

			if(copy_to_user((int *)arg, &data, sizeof(int))) {
				if(data ==1){
					 atomic_set(&key_flag, 1);
					}
					ret = -EFAULT;
					break;
			}
			break;
		case MY_IOCTL_CMD_GET_DIST:
			printk("fishing: MY_IOCTL_CMD_GET_DIST\n");

			spin_lock_irqsave(&echo_lock,flags);
			WRITE_ONCE(my_flag, 0);
			isr_count = 0;
			dist_us = 0;
			measuring = 1;
			spin_unlock_irqrestore(&echo_lock,flags);

			hcsr04_trig_high();
			udelay(10);
			hcsr04_trig_low();

			wait_ret = wait_event_interruptible_timeout(my_waitqueue,
				READ_ONCE(my_flag) != 0, msecs_to_jiffies(100));

			spin_lock_irqsave(&echo_lock,flags);
			measuring = 0;
			data = dist_us;
			WRITE_ONCE(my_flag, 0);
			spin_unlock_irqrestore(&echo_lock,flags);

			msleep(60);

			if(wait_ret < 0) {
				ret = (int)wait_ret;
				break;
			}
			if(wait_ret == 0) {
				ret = -ETIMEDOUT;
				break;
			}
			if(data <= 0 || data > 40000) {
				ret = -ERANGE;
				break;
			}
			if(copy_to_user((int __user *)arg, &data, sizeof(int))) {
				ret = -EFAULT;
				break;
			}
			break;

		case MY_IOCTL_CMD_BUZZER_ON:
			if(copy_from_user(&data, (int __user *)arg, sizeof(int))) {
				ret = -EFAULT;
				break;
			}
			ret = buzzer_on(data);
			break;

		case MY_IOCTL_CMD_BUZZER_OFF:
			ret = buzzer_off();
			break;

		default:
			printk("fishing: unknown command\n");
			ret = -EINVAL;
			break;
	}

out:
	mutex_unlock(&fishing_lock);
	return ret;
}

static ssize_t device_read(struct file *filp, char __user *buf, size_t count, loff_t *f_pos)
{
	size_t rlen;

	printk("fishing: device_read (minor = %d)\n", iminor(filp->f_path.dentry->d_inode));
	rlen = MAX_BUF;
	if(rlen > count) {
		rlen = count;
	}
	if(copy_to_user(buf, rbuf, rlen)) {
		return -EFAULT;
	}
	printk("fishing: read %zu bytes\n", rlen);
	return rlen;
}

static ssize_t device_write(struct file *filp, const char __user *buf, size_t count, loff_t *f_pos)
{
	size_t wlen;

	printk("fishing: device_write (minor = %d)\n", iminor(filp->f_path.dentry->d_inode));
	wlen = MAX_BUF;
	if(wlen > count) {
		wlen = count;
	}
	if(copy_from_user(wbuf, buf, wlen)) {
		return -EFAULT;
	}
	printk("fishing: wrote %zu bytes\n", wlen);
	return wlen;
}

static int device_open(struct inode *inode, struct file *filp)
{
	printk("fishing: device_open (minor = %d)\n", iminor(inode));
	if(!READ_ONCE(ready)) {
		return -ENODEV;
	}
	return 0;
}

static int device_release(struct inode *inode, struct file *filp)
{
	printk("fishing: device_release\n");
	return 0;
}

static const struct file_operations my_fops = {
	.owner = THIS_MODULE,
	.open = device_open,
	.release = device_release,
	.read = device_read,
	.write = device_write,
	.unlocked_ioctl = device_ioctl,
};
/*key 채터링 방지-request_threaded_irq*/
static irqreturn_t key_isr(int irq, void *dev_id)
{
	static int count;
	unsigned int data;

	msleep(20);

	data = ioread32((void *)(rio_base + RIO_IN)) & (0x1 << GPIO_KEY);

	if((data & (0x1<<GPIO_KEY))==0){
		atomic_set(&key_flag,1);
		printk("fishing: key_isr(): count = %d\n", ++count);
	}

	return IRQ_HANDLED;
}

static irqreturn_t hcsr04_isr(int irq, void *dev_id)
{
	static ktime_t start;
	ktime_t end, time;
	unsigned long flags;
	int wait_flag =0;

	spin_lock_irqsave(&echo_lock,flags);

	if(!measuring) {
		spin_unlock_irqrestore(&echo_lock,flags);
		return IRQ_HANDLED;
	}

	isr_count++;

	if(isr_count == 1) {
		start = ktime_get();
	} else if(isr_count == 2) {
		end = ktime_get();
		time = ktime_sub(end, start);
		dist_us = ktime_to_us(time);
		measuring = 0;

		WRITE_ONCE(my_flag, 1);
		wait_flag=1;
	}

	spin_unlock_irqrestore(&echo_lock,flags);
	
	if(wait_flag){
		wake_up_interruptible(&my_waitqueue);
	}

	return IRQ_HANDLED;
}

static const struct of_device_id my_fishing_of_match[] = {
	{ .compatible = "my-fishing" },
	{ },
};
MODULE_DEVICE_TABLE(of, my_fishing_of_match);

static int driver_probe(struct platform_device *pdev)
{
	int ret, i;
	struct resource *res;
	u32 led_status = 0;

	printk("fishing: driver_probe\n");

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if(!res) {
		return -ENODEV;
	}
	io_phy_base = res->start;
	io_phy_size = res->end - res->start + 1;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 1);
	if(!res) {
		return -ENODEV;
	}
	rio_phy_base = res->start;
	rio_phy_size = res->end - res->start + 1;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 2);
	if(!res) {
		return -ENODEV;
	}
	pads_phy_base = res->start;
	pads_phy_size = res->end - res->start + 1;

	irq_key = platform_get_irq(pdev, 0);
	if(irq_key < 0) {
		return irq_key;
	}
	irq_echo = platform_get_irq(pdev, 1);
	if(irq_echo < 0) {
		return irq_echo;
	}

	io_base = (unsigned long)ioremap(io_phy_base, io_phy_size);
	if(io_base == 0) {
		ret = -ENOMEM;
		goto err0;
	}
	rio_base = (unsigned long)ioremap(rio_phy_base, rio_phy_size);
	if(rio_base == 0) {
		ret = -ENOMEM;
		goto err1;
	}
	pads_base = (unsigned long)ioremap(pads_phy_base, pads_phy_size);
	if(pads_base == 0) {
		ret = -ENOMEM;
		goto err2;
	}

	led_init(LED_GREEN_GPIO);
    led_init(LED_YELLOW_GPIO);
    led_init(LED_RED_GPIO);
    led_init(LED_BITE_GPIO);

	device_property_read_u32(&pdev->dev, "led_status", &led_status);
	if(led_status) {
		led_green_on();
	} else {
		led_green_off();
	}

	timer_setup(&bite_timer, bite_timer_handler, 0);

	key_interrupt_init();
	hcsr04_init();
	hcsr04_interrupt_init();

	measuring = 0;
	isr_count = 0;
	dist_us = 0;
	WRITE_ONCE(my_flag, 0);

	atomic_set(&key_flag,0);

	ret = request_threaded_irq(irq_key,NULL, key_isr, IRQF_ONESHOT, "key_int", NULL);
	if(ret) {
		printk("fishing: KEY IRQ registration failed\n");
		goto err3;
	}
	irq_enabled = 1;

	ret = request_irq(irq_echo, hcsr04_isr, 0, "hcsr04_int", NULL);
	if(ret) {
		printk("fishing: ECHO IRQ registration failed\n");
		goto err4;
	}

	buzzer_pwm = pwm_get(&pdev->dev, NULL);
	if(IS_ERR(buzzer_pwm)) {
		ret = PTR_ERR(buzzer_pwm);
		goto err5;
	}
	ret = buzzer_off();
	if(ret) {
		goto err6;
	}

	devt = MKDEV(device_major, device_minor_start);
	ret = register_chrdev_region(devt, device_minor_count, DEVICE_NAME);
	if(ret < 0) {
		goto err6;
	}

	for(i = 0; i < MAX_BUF; i++) {
		rbuf[i] = 'A' + i;
		wbuf[i] = 0;
	}

	my_cdev = cdev_alloc();
	if(my_cdev == NULL) {
		ret = -ENOMEM;
		goto err7;
	}
	my_cdev->ops = &my_fops;
	my_cdev->owner = THIS_MODULE;

	WRITE_ONCE(ready, true);
	ret = cdev_add(my_cdev, devt, device_minor_count);
	if(ret) {
		WRITE_ONCE(ready, false);
		kobject_put(&my_cdev->kobj);
		my_cdev = NULL;
		goto err7;
	}

	printk("fishing: ready (major=%u, minor=%u)\n", device_major, device_minor_start);
	return 0;

err7:
	unregister_chrdev_region(devt, device_minor_count);
err6:
	pwm_put(buzzer_pwm);
err5:
	free_irq(irq_echo, NULL);
err4:
	free_irq(irq_key, NULL);
	irq_enabled = 0;
err3:
	timer_shutdown_sync(&bite_timer);

	led_green_off();
    led_yellow_off();
    led_red_off();
	led_bite_off();
	hcsr04_trig_low();
	iounmap((void  *)pads_base);
err2:
	iounmap((void  *)rio_base);
err1:
	iounmap((void  *)io_base);
err0:
	return ret;
}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 11, 0)
static void driver_remove(struct platform_device *pdev)
#else
static int driver_remove(struct platform_device *pdev)
#endif
{
	printk("fishing: driver_remove\n");

	cdev_del(my_cdev);
	mutex_lock(&fishing_lock);
	WRITE_ONCE(ready, false);

	if(!irq_enabled) {
		enable_irq(irq_key);
	}
	free_irq(irq_key, NULL);
	free_irq(irq_echo, NULL);
	irq_enabled = 0;

	timer_shutdown_sync(&bite_timer);

	led_green_off();
    led_yellow_off();
    led_red_off();
	hcsr04_trig_low();
	buzzer_off();
	pwm_put(buzzer_pwm);

	iounmap((void  *)pads_base);
	iounmap((void  *)rio_base);
	iounmap((void  *)io_base);

	unregister_chrdev_region(devt, device_minor_count);
	mutex_unlock(&fishing_lock);

#if LINUX_VERSION_CODE < KERNEL_VERSION(6, 11, 0)
	return 0;
#endif
}

static struct platform_driver my_platform_driver = {
	.probe = driver_probe,
	.remove = driver_remove,
	.driver = {
		.name = DEVICE_NAME,
		.owner = THIS_MODULE,
		.of_match_table = my_fishing_of_match,
	},
};

static int __init platform_device_init(void)
{
	int ret;

	printk("fishing: platform_device_init\n");
	ret = platform_driver_register(&my_platform_driver);
	if(ret) {
		printk("fishing: platform_driver_register failed (ret=%d)\n", ret);
	}
	return ret;
}

static void __exit platform_device_exit(void)
{
	printk("fishing: platform_device_exit\n");
	platform_driver_unregister(&my_platform_driver);
}

module_init(platform_device_init);
module_exit(platform_device_exit);
MODULE_LICENSE("GPL");
