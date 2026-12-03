#include <iostream>
#include <memory>
#include <windows.h>
#include "StoreDomain.h"
#include "OrderSystem.h"

class ConsoleAuditListener : public IOrderListener {
private:
    std::string tag_;
public:
    explicit ConsoleAuditListener(std::string tag) : tag_(std::move(tag)) {}
    void onOrderStatusChanged(const OrderStatusEvent& event) override {
        std::cout << "[" << tag_ << "] Заказ #" << event.orderId
            << " (" << event.customer << "): "
            << statusToString(event.previousStatus) << " -> "
            << statusToString(event.currentStatus)
            << " | Сумма: " << event.orderAmount.format() << "\n";
    }
};

void printSeparator(const std::string& title) {
    std::cout << "\n======================================================\n"
        << "  " << title << "\n"
        << "======================================================\n";
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);

    // Подготовка каталога товаров (из Лабораторной №1)
    Smartphone phone("iPhone 15 Pro", Money::fromRubles(110000.0), Quantity(10), Weight::fromKg(0.22));
    Laptop laptop("MacBook Air M3", Money::fromRubles(145000.0), Quantity(5), Weight::fromKg(1.25));
    Jacket jacket("Зимняя куртка", Money::fromRubles(12000.0), Quantity(15), Weight::fromKg(1.8));
    Milk milk("Молоко 1л", Money::fromRubles(110.0), Quantity(50), Weight::fromKg(1.05));
    auto promoStickerPack = std::make_shared<Milk>("Фирменный стикерпак", Money::fromRubles(500.0), Quantity(100), Weight::fromKg(0.05));

    OrderCenter center;
    ConsoleAuditListener auditListener("AuditLogger");

    // -------------------------------------------------------------------------
    // СЦЕНАРИЙ 1: Создание заказа, добавление позиций и процентная скидка
    // -------------------------------------------------------------------------
    printSeparator("СЦЕНАРИЙ 1: Создание заказа, позиции и скидка 10%");
    auto order1 = center.createOrder("Анна Зыкова", "Иркутск");
    order1->subscribe(&auditListener);

    auto discount10 = std::make_shared<ItemsPercentPromotion>(10);
    (*order1)
        .addProduct(phone, 1)
        .addProduct(milk, 2)
        .applyPromotion(discount10);

    std::cout << order1->summary() << "\n";

    // -------------------------------------------------------------------------
    // СЦЕНАРИЙ 2: Выбор доставки, отказ по весу/региону и кэширование в Proxy
    // -------------------------------------------------------------------------
    printSeparator("СЦЕНАРИЙ 2: DeliveryProxy (отказ, расчёт, cache hit)");
    auto order2 = center.createOrder("Иван Петров", "Москва");
    order2->addProduct(jacket, 8); // Вес: 8 * 1.8 = 14.4 кг

    auto postProxy = std::make_shared<ShippingProxy>(std::make_shared<PostalShipping>());
    auto courierProxy = std::make_shared<ShippingProxy>(std::make_shared<CourierShipping>());

    // Попытка назначить Почту (лимит 10 кг, заказ 14.4 кг -> отказ без изменения заказа)
    try {
        std::cout << "Пробуем назначить Почту на заказ весом " << order2->totalWeight().format() << "...\n";
        order2->assignShipping(postProxy);
    }
    catch (const std::exception& ex) {
        std::cout << "Ожидаемый отказ: " << ex.what() << "\n";
    }

    // Попытка доставки в неподдерживаемый регион
    try {
        std::cout << "Запрос расчёта для региона 'Владивосток'...\n";
        courierProxy->computeCost(order2->totalWeight(), "Владивосток");
    }
    catch (const std::exception& ex) {
        std::cout << "Ожидаемый отказ по региону: " << ex.what() << "\n";
    }

    // Назначаем Курьера (до 20 кг -> доступно)
    order2->assignShipping(courierProxy);
    std::cout << "Первый расчёт стоимости доставки: " << order2->shippingCost().format() << "\n";
    std::cout << "Повторный расчёт (должен сработать кэш): " << order2->shippingCost().format() << "\n";

    // Меняем вес (добавляем товар) -> инвалидация ключа кэша
    order2->addProduct(phone, 1);
    std::cout << "Расчёт после изменения веса (новый ключ кэша): " << order2->shippingCost().format() << "\n";

    std::cout << "\nЛоги CourierProxy:\n";
    for (const auto& logEntry : courierProxy->logs()) {
        std::cout << "  " << logEntry << "\n";
    }

    // -------------------------------------------------------------------------
    // СЦЕНАРИЙ 3: Смена статуса, Observer, отписка и защита от повторной оплаты
    // -------------------------------------------------------------------------
    printSeparator("СЦЕНАРИЙ 3: Жизненный цикл, Observer и отписка");
    order1->assignShipping(courierProxy);
    order1->changeStatus(OrderStatus::Paid);
    // Повторная установка Paid не вызывает событие и не удваивает оборот
    order1->changeStatus(OrderStatus::Paid);

    std::cout << "Валовый оборот после оплаты заказа #1: " << center.grossTurnover().format() << "\n";

    // Отписываем внешний логгер и переводим заказ в Shipped -> Delivered
    order1->unsubscribe(&auditListener);
    order1->changeStatus(OrderStatus::Shipped);
    order1->changeStatus(OrderStatus::Delivered);
    std::cout << "Заказ #1 доставлен (внешний логгер был отписан). Активных заказов у Анны: "
        << center.activeOrdersCount("Анна Зыкова") << "\n";

    // Изменение цены товара в каталоге не влияет на уже оплаченный заказ #1
    phone.setUnitPrice(Money::fromRubles(130000.0));
    std::cout << "Цена iPhone в каталоге выросла, но сумма оплаченного заказа #1 осталась: "
        << order1->totalPayable().format() << "\n";

    // -------------------------------------------------------------------------
    // СЦЕНАРИЙ 4: Комбинация всех 4 акций на одном заказе
    // -------------------------------------------------------------------------
    printSeparator("СЦЕНАРИЙ 4: Применение 4 акций одновременно");
    auto order3 = center.createOrder("Елена Смирнова", "Санкт-Петербург");
    (*order3)
        .addProduct(laptop, 1)
        .assignShipping(courierProxy)
        .applyPromotion(std::make_shared<ItemsPercentPromotion>(10))
        .applyPromotion(std::make_shared<FreeShippingPromotion>())
        .applyPromotion(std::make_shared<BonusCashbackPromotion>(5))
        .applyPromotion(std::make_shared<GiftItemPromotion>(promoStickerPack));

    // Повторное применение подарка не добавляет второй подарок
    order3->applyPromotion(std::make_shared<GiftItemPromotion>(promoStickerPack));

    std::cout << order3->summary() << "\n";
    order3->changeStatus(OrderStatus::Paid);
    std::cout << "Начислено бонусов на кошелёк Елены: " << center.customerBonuses("Елена Смирнова").format() << "\n";

    // -------------------------------------------------------------------------
    // СЦЕНАРИЙ 5: Лимит активных заказов (5), отмена и возврат средств
    // -------------------------------------------------------------------------
    printSeparator("СЦЕНАРИЙ 5: Лимит активных заказов и отмена");
    for (int i = 1; i <= 5; ++i) {
        auto ord = center.createOrder("Дмитрий Козлов", "Новосибирск");
        ord->addProduct(milk, 1);
    }
    std::cout << "Активных заказов у Дмитрия: " << center.activeOrdersCount("Дмитрий Козлов") << "\n";

    try {
        std::cout << "Пытаемся создать 6-й активный заказ...\n";
        center.createOrder("Дмитрий Козлов", "Новосибирск");
    }
    catch (const std::exception& ex) {
        std::cout << "Сработал лимит: " << ex.what() << "\n";
    }

    // Отменяем один из заказов Дмитрия -> освобождается слот
    for (const auto& ord : center.allOrders()) {
        if (ord->customer() == "Дмитрий Козлов" && ord->status() == OrderStatus::Created) {
            ord->changeStatus(OrderStatus::Cancelled);
            std::cout << "Заказ #" << ord->id() << " отменён. Активных заказов теперь: "
                << center.activeOrdersCount("Дмитрий Козлов") << "\n";
            break;
        }
    }

    auto orderAfterCancel = center.createOrder("Дмитрий Козлов", "Новосибирск");
    std::cout << "После отмены успешно создан новый заказ #" << orderAfterCancel->id() << "\n";

    // Проверка возврата при отмене оплаченного заказа (#2)
    order2->changeStatus(OrderStatus::Paid);
    std::cout << "\nВаловый оборот до отмены заказа #2: " << center.grossTurnover().format() << "\n";
    order2->changeStatus(OrderStatus::Cancelled);
    std::cout << "Заказ #2 отменён после оплаты.\n"
        << "Валовый оборот: " << center.grossTurnover().format() << "\n"
        << "Возвраты: " << center.totalRefunds().format() << "\n"
        << "Чистый оборот: " << center.netTurnover().format() << "\n";

    return 0;
}
